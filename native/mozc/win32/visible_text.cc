#include "win32/catj/visible_text.h"

#include <oleauto.h>
#include <wil/resource.h>
#include <wrl/implements.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <numeric>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace mozc::win32 {
namespace {

using Element = wil::com_ptr_nothrow<IUIAutomationElement>;
using Range = wil::com_ptr_nothrow<IUIAutomationTextRange>;
using Text = wil::com_ptr_nothrow<IUIAutomationTextPattern>;
using Clock = std::chrono::steady_clock;
constexpr auto kStart = TextPatternRangeEndpoint_Start;
constexpr auto kEnd = TextPatternRangeEndpoint_End;
constexpr int kVisibleTextLimit = 256;
constexpr int kMaxAncestors = 20;

class DocumentEvents final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
    IUIAutomationFocusChangedEventHandler, IUIAutomationEventHandler,
    IUIAutomationStructureChangedEventHandler,
    IUIAutomationPropertyChangedEventHandler> {
 public:
  explicit DocumentEvents(std::shared_ptr<std::atomic<uint64_t>> events)
      : events_(std::move(events)) {}

  IFACEMETHODIMP HandleFocusChangedEvent(IUIAutomationElement*) override {
    return OnChange();
  }
  IFACEMETHODIMP HandleAutomationEvent(IUIAutomationElement*, EVENTID) override {
    return OnChange();
  }
  IFACEMETHODIMP HandleStructureChangedEvent(
      IUIAutomationElement*, StructureChangeType, SAFEARRAY*) override {
    return OnChange();
  }
  IFACEMETHODIMP HandlePropertyChangedEvent(
      IUIAutomationElement*, PROPERTYID, VARIANT) override {
    return OnChange();
  }

 private:
  HRESULT OnChange() {
    events_->fetch_add(1, std::memory_order_relaxed);
    return S_OK;
  }
  std::shared_ptr<std::atomic<uint64_t>> events_;
};

bool SameElement(IUIAutomation* uia, const Element& a, const Element& b) {
  BOOL equal = FALSE;
  return a && b && SUCCEEDED(uia->CompareElements(a.get(), b.get(), &equal)) &&
         equal;
}

bool IsPassword(IUIAutomationElement* element) {
  BOOL password = TRUE;
  return FAILED(element->get_CurrentIsPassword(&password)) || password;
}

bool IsProvenEdit(const Element& element, CONTROLTYPEID type) {
  if (type != UIA_EditControlTypeId) return false;
  wil::unique_variant password;
  if (FAILED(element->GetCurrentPropertyValueEx(
          UIA_IsPasswordPropertyId, TRUE, password.reset_and_addressof()))) {
    return false;
  }
  if (password.vt == VT_BOOL) return password.boolVal == VARIANT_FALSE;
  // Edit controls that omit the default password property must also expose a
  // normal writable value pattern. Check its metadata without reading Value.
  wil::com_ptr_nothrow<IUIAutomationValuePattern> value;
  BOOL readonly = TRUE;
  return SUCCEEDED(element->GetCurrentPatternAs(
             UIA_ValuePatternId, IID_PPV_ARGS(&value))) &&
         value && SUCCEEDED(value->get_CurrentIsReadOnly(&readonly)) &&
         !readonly;
}

struct FocusedContent {
  Element edit;
  Element document;
  RECT edit_bounds;
};

std::optional<FocusedContent> FindFocusedContent(
    IUIAutomation* uia, IUIAutomationTreeWalker* walker, HWND root,
    DWORD process) {
  Element current;
  FocusedContent content;
  if (FAILED(uia->GetFocusedElement(&current))) return std::nullopt;
  for (int depth = 0; current && depth < kMaxAncestors; ++depth) {
    CONTROLTYPEID type = 0;
    int element_process = 0;
    if (IsPassword(current.get()) ||
        FAILED(current->get_CurrentControlType(&type)) ||
        FAILED(current->get_CurrentProcessId(&element_process)) ||
        static_cast<DWORD>(element_process) != process) {
      return std::nullopt;
    }
    if (!content.edit && IsProvenEdit(current, type)) {
      BOOL focused = FALSE, offscreen = TRUE, enabled = FALSE;
      if (FAILED(current->get_CurrentHasKeyboardFocus(&focused)) || !focused ||
          FAILED(current->get_CurrentIsOffscreen(&offscreen)) || offscreen ||
          FAILED(current->get_CurrentIsEnabled(&enabled)) || !enabled ||
          FAILED(current->get_CurrentBoundingRectangle(&content.edit_bounds)) ||
          IsRectEmpty(&content.edit_bounds)) {
        return std::nullopt;
      }
      content.edit = current;
    } else if (content.edit && !content.document &&
               type == UIA_DocumentControlTypeId) {
      content.document = current;
    }
    UIA_HWND owner = nullptr;
    if (SUCCEEDED(current->get_CurrentNativeWindowHandle(&owner)) &&
        reinterpret_cast<HWND>(owner) == root) {
      return content.edit ? std::optional(std::move(content)) : std::nullopt;
    }
    Element parent;
    if (FAILED(walker->GetParentElement(current.get(), &parent))) break;
    current = std::move(parent);
  }
  return std::nullopt;
}

std::optional<RECT> SingleRectangle(const Range& range) {
  SAFEARRAY* raw = nullptr;
  const HRESULT result = range->GetBoundingRectangles(&raw);
  const auto destroy = [](SAFEARRAY* array) { if (array) SafeArrayDestroy(array); };
  std::unique_ptr<SAFEARRAY, decltype(destroy)> rectangles(raw, destroy);
  LONG lower = 0, upper = 0;
  if (FAILED(result) || !raw || SafeArrayGetDim(raw) != 1 ||
      FAILED(SafeArrayGetLBound(raw, 1, &lower)) ||
      FAILED(SafeArrayGetUBound(raw, 1, &upper)) || upper - lower != 3) {
    return std::nullopt;
  }
  std::array<double, 4> values;
  for (double& value : values) {
    if (FAILED(SafeArrayGetElement(raw, &lower, &value)) ||
        !std::isfinite(value) || std::abs(value) > 1'000'000) {
      return std::nullopt;
    }
    ++lower;
  }
  const auto [x, y, width, height] = values;
  if (width < 0 || height <= 0) return std::nullopt;
  return RECT{static_cast<LONG>(std::floor(x)), static_cast<LONG>(std::floor(y)),
              static_cast<LONG>(std::ceil(x + width)),
              static_cast<LONG>(std::ceil(y + height))};
}

POINT AtVerticalCenter(const RECT& rect, LONG x) {
  return POINT{x, std::midpoint(rect.top, rect.bottom)};
}

std::optional<POINT> GetCaret(const FocusedContent& content,
                              const commands::CatjCaptureAnchor& anchor) {
  // TSF may supply a current position even when the provider has no caret
  // pattern. Validate it against the focused element before using it.
  const POINT tsf = {anchor.caret_x(), anchor.caret_y()};
  if (anchor.has_caret_x() && anchor.has_caret_y() &&
      PtInRect(&content.edit_bounds, tsf)) return tsf;

  wil::com_ptr_nothrow<IUIAutomationTextPattern2> pattern;
  BOOL active = FALSE;
  Range caret;
  if (FAILED(content.edit->GetCurrentPatternAs(
          UIA_TextPattern2Id, IID_PPV_ARGS(&pattern))) ||
      !pattern || FAILED(pattern->GetCaretRange(&active, &caret)) ||
      !active || !caret) return std::nullopt;
  if (const auto rect = SingleRectangle(caret)) {
    const POINT point = AtVerticalCenter(*rect, rect->left);
    if (PtInRect(&content.edit_bounds, point)) return point;
  }
  // Use the edge of a neighboring glyph when the empty range has no box.
  for (const bool following : {true, false}) {
    Range adjacent;
    int moved = 0;
    wil::unique_variant flow;
    if (FAILED(caret->Clone(&adjacent)) || !adjacent ||
        FAILED(adjacent->MoveEndpointByUnit(following ? kEnd : kStart,
            TextUnit_Character, following ? 1 : -1, &moved)) ||
        moved != (following ? 1 : -1) ||
        FAILED(adjacent->GetAttributeValue(
            UIA_TextFlowDirectionsAttributeId, flow.reset_and_addressof())) ||
        flow.vt != VT_I4 ||
        (flow.lVal != FlowDirections_Default && flow.lVal != FlowDirections_RightToLeft)) {
      continue;
    }
    if (const auto rect = SingleRectangle(adjacent)) {
      const bool use_left_edge = following != (flow.lVal == FlowDirections_RightToLeft);
      const POINT point = AtVerticalCenter(*rect, use_left_edge ? rect->left : rect->right);
      if (PtInRect(&content.edit_bounds, point)) return point;
    }
  }
  return std::nullopt;
}

struct TextSide {
  std::string utf16le;
  bool clipped = false;
};

std::optional<TextSide> ReadFieldSide(const Range& field, const Range& composition,
                                      bool before, const std::function<bool()>& current) {
  const int limit = before ? 1024 : 512;
  const auto anchor = before ? kStart : kEnd;
  const auto outside = before ? kEnd : kStart;
  int containment = 0;
  if (FAILED(composition->CompareEndpoints(anchor, field.get(), anchor, &containment)) ||
      (before ? containment < 0 : containment > 0)) return std::nullopt;
  Range side;
  if (FAILED(composition->Clone(&side)) || !side ||
      FAILED(side->MoveEndpointByRange(outside, composition.get(), anchor))) {
    return std::nullopt;
  }
  int moved = 0, remaining = 0;
  if (FAILED(side->MoveEndpointByUnit(
          anchor, TextUnit_Character, before ? -limit : limit, &moved)) ||
      FAILED(side->CompareEndpoints(anchor, field.get(), anchor, &remaining))) {
    return std::nullopt;
  }
  if (before ? remaining < 0 : remaining > 0) {
    if (FAILED(side->MoveEndpointByRange(anchor, field.get(), anchor))) {
      return std::nullopt;
    }
    remaining = 0;
  }
  wil::unique_bstr string;
  // Reading the suffix with GetText would keep the wrong end on truncation.
  // Reject a provider whose UTF-16 length exceeds the requested range.
  if (!current() || FAILED(side->GetText(limit + 1, &string)) ||
      SysStringLen(string.get()) > static_cast<UINT>(limit)) return std::nullopt;
  return TextSide{
      std::string(reinterpret_cast<const char*>(string ? string.get() : L""),
                  SysStringLen(string.get()) * sizeof(wchar_t)), remaining != 0};
}

void ReadField(const FocusedContent& content, const std::function<bool()>& current,
               commands::Context& output) {
  wil::com_ptr_nothrow<IUIAutomationTextEditPattern> edit_pattern;
  Range composition, field;
  if (FAILED(content.edit->GetCurrentPatternAs(
          UIA_TextEditPatternId, IID_PPV_ARGS(&edit_pattern))) ||
      !edit_pattern || FAILED(edit_pattern->GetActiveComposition(&composition)) ||
      !composition || FAILED(edit_pattern->get_DocumentRange(&field)) || !field) return;
  int length = 0;
  if (FAILED(composition->CompareEndpoints(kStart, composition.get(), kEnd, &length)) ||
      length >= 0) return;
  if (const auto before = ReadFieldSide(field, composition, true, current)) {
    output.set_catj_preceding_utf16le(before->utf16le);
    output.set_catj_left_clipped(before->clipped);
  }
  if (const auto after = ReadFieldSide(field, composition, false, current)) {
    auto* data = output.mutable_catj_caret_context();
    data->set_version(1);
    data->set_following_utf16le(after->utf16le);
    data->set_right_clipped(after->clipped);
  }
}

bool IsBodyType(CONTROLTYPEID type) {
  switch (type) {
    case UIA_DocumentControlTypeId:
    case UIA_GroupControlTypeId:
    case UIA_PaneControlTypeId:
    case UIA_TextControlTypeId:
    case UIA_ListControlTypeId:
    case UIA_ListItemControlTypeId:
    case UIA_HyperlinkControlTypeId:
    case UIA_TableControlTypeId:
    case UIA_DataItemControlTypeId:
      return true;
    default:
      return false;
  }
}

bool InDocumentBody(IUIAutomation* uia, IUIAutomationTreeWalker* walker,
                    Element element, const FocusedContent& content) {
  for (int depth = 0; element && depth < kMaxAncestors; ++depth) {
    CONTROLTYPEID type = 0;
    BOOL offscreen = TRUE;
    if (FAILED(element->get_CurrentControlType(&type)) || !IsBodyType(type) ||
        IsPassword(element.get()) || FAILED(element->get_CurrentIsOffscreen(&offscreen)) ||
        offscreen || SameElement(uia, element, content.edit)) return false;
    wil::unique_variant landmark;
    if (SUCCEEDED(element->GetCurrentPropertyValueEx(
            UIA_LandmarkTypePropertyId, TRUE, landmark.reset_and_addressof())) &&
        landmark.vt == VT_I4 && landmark.lVal == UIA_NavigationLandmarkTypeId) return false;
    if (type == UIA_DocumentControlTypeId) {
      return SameElement(uia, element, content.document);
    }
    Element parent;
    if (FAILED(walker->GetParentElement(element.get(), &parent))) return false;
    element = std::move(parent);
  }
  return false;
}

struct VisibleLine {
  Range range;
  RECT bounds;
  bool left_clipped = false;
  bool right_clipped = false;
};

bool ClipEndpoint(VisibleLine& line, const Range& limit,
                  TextPatternRangeEndpoint endpoint) {
  int relative = 0;
  if (FAILED(line.range->CompareEndpoints(endpoint, limit.get(), endpoint, &relative))) {
    return false;
  }
  const bool start = endpoint == kStart;
  if (start ? relative >= 0 : relative <= 0) return true;
  (start ? line.left_clipped : line.right_clipped) = true;
  return SUCCEEDED(line.range->MoveEndpointByRange(endpoint, limit.get(), endpoint));
}

std::optional<VisibleLine> VisiblePart(const Range& line, const Range& visible,
                                       const Text& pattern, const RECT& area) {
  VisibleLine result;
  if (FAILED(line->Clone(&result.range)) || !result.range ||
      !ClipEndpoint(result, visible, kStart) || !ClipEndpoint(result, visible, kEnd)) {
    return std::nullopt;
  }
  const auto initial = SingleRectangle(result.range);
  if (!initial || initial->top < area.top || initial->bottom > area.bottom ||
      initial->right <= area.left || initial->left >= area.right) return std::nullopt;
  for (const auto endpoint : {kStart, kEnd}) {
    const bool start = endpoint == kStart;
    if (start ? initial->left >= area.left : initial->right <= area.right) continue;
    const POINT point = AtVerticalCenter(*initial, start ? area.left + 1 : area.right - 1);
    Range edge;
    if (FAILED(pattern->RangeFromPoint(point, &edge)) || !edge ||
        !ClipEndpoint(result, edge, endpoint)) return std::nullopt;
  }
  const auto bounds = SingleRectangle(result.range);
  if (!bounds || bounds->left < area.left || bounds->right > area.right ||
      bounds->top < area.top || bounds->bottom > area.bottom ||
      IsRectEmpty(&*bounds)) return std::nullopt;
  result.bounds = *bounds;
  return result;
}

Element ResolveHit(IUIAutomationTreeWalker* walker, Element hit, POINT point) {
  int visited = 0;
  for (int depth = 0; hit && depth < kMaxAncestors; ++depth) {
    CONTROLTYPEID type = 0;
    if (FAILED(hit->get_CurrentControlType(&type)) || !IsBodyType(type)) return {};
    if (type == UIA_TextControlTypeId || type == UIA_HyperlinkControlTypeId) return hit;
    Element child, match;
    if (FAILED(walker->GetFirstChildElement(hit.get(), &child))) return {};
    while (child) {
      RECT bounds;
      BOOL offscreen = TRUE;
      if (++visited > 48 ||
          FAILED(child->get_CurrentBoundingRectangle(&bounds)) ||
          FAILED(child->get_CurrentIsOffscreen(&offscreen))) return {};
      if (!offscreen && PtInRect(&bounds, point)) {
        // A container can be the provider's hit even if children overlap.
        // In that case it cannot establish which child's text was visible.
        if (match) return {};
        match = child;
      }
      Element sibling;
      if (FAILED(walker->GetNextSiblingElement(child.get(), &sibling))) return {};
      child = std::move(sibling);
    }
    if (!match) return hit;
    hit = std::move(match);
  }
  return {};
}

bool IsClearBodyLine(IUIAutomation* uia, IUIAutomationTreeWalker* walker,
                     HWND root, const FocusedContent& content,
                     const Text& pattern, const VisibleLine& line) {
  RECT overlap;
  if (IntersectRect(&overlap, &line.bounds, &content.edit_bounds)) return false;
  const auto& bounds = line.bounds;
  const LONG middle = std::midpoint(bounds.left, bounds.right - 1);
  // The integer rectangle rounds outward. Hit-test inside the endpoint glyphs.
  const LONG inset = (std::min)(4L, (bounds.right - bounds.left) / 8);
  const LONG left = (std::min)(bounds.left + inset, middle);
  const LONG right = (std::max)(bounds.right - 1 - inset, middle);
  for (const LONG x : {left, middle, right}) {
    const POINT point = AtVerticalCenter(bounds, x);
    const HWND foreground = WindowFromPoint(point);
    Element hit;
    Range hit_text, point_range;
    CONTROLTYPEID type = 0;
    int before_hit = 0, after_hit = 0, after_line = 0, before_line = 0;
    if (!foreground || GetAncestor(foreground, GA_ROOT) != root ||
        FAILED(uia->ElementFromPoint(point, &hit))) return false;
    hit = ResolveHit(walker, std::move(hit), point);
    if (!InDocumentBody(uia, walker, hit, content) ||
        FAILED(hit->get_CurrentControlType(&type)) ||
        FAILED(pattern->RangeFromChild(hit.get(), &hit_text)) || !hit_text ||
        FAILED(pattern->RangeFromPoint(point, &point_range)) || !point_range ||
        FAILED(point_range->CompareEndpoints(kStart, hit_text.get(), kStart, &before_hit)) ||
        FAILED(point_range->CompareEndpoints(kStart, hit_text.get(), kEnd, &after_hit)) ||
        FAILED(point_range->CompareEndpoints(kStart, line.range.get(), kStart, &before_line)) ||
        FAILED(point_range->CompareEndpoints(kStart, line.range.get(), kEnd, &after_line)) ||
        before_hit < 0 || after_hit > 0 || before_line < 0 || after_line > 0) return false;
    if (type != UIA_TextControlTypeId && type != UIA_HyperlinkControlTypeId) {
      // A provider may report the paragraph wrapper and include its trailing
      // separator in that range. Require the same single rendered line.
      const auto wrapper = SingleRectangle(hit_text);
      if (!wrapper || !EqualRect(&bounds, &*wrapper)) return false;
    }
  }
  Element enclosing;
  wil::com_ptr_nothrow<IUIAutomationElementArray> children;
  int count = 0;
  if (FAILED(line.range->GetEnclosingElement(&enclosing)) ||
      !InDocumentBody(uia, walker, std::move(enclosing), content) ||
      FAILED(line.range->GetChildren(&children)) ||
      (children && FAILED(children->get_Length(&count))) || count > 16) return false;
  for (int i = 0; i < count; ++i) {
    Element child;
    if (FAILED(children->GetElement(i, &child)) ||
        !InDocumentBody(uia, walker, std::move(child), content)) return false;
  }
  return true;
}

auto DistanceKey(const RECT& bounds, const POINT& caret) {
  const long long dx = (std::max)({0L, bounds.left - caret.x, caret.x - bounds.right});
  const long long dy = (std::max)({0L, bounds.top - caret.y, caret.y - bounds.bottom});
  return std::tuple(dx * dx + dy * dy, bounds.top, bounds.left);
}

void ReadVisible(IUIAutomation* uia, IUIAutomationTreeWalker* walker, HWND root,
                 const FocusedContent& content, POINT caret,
                 const std::function<bool()>& current,
                 const std::function<bool()>& may_read,
                 commands::Context& output) {
  Text pattern;
  RECT document, client;
  if (!content.document ||
      FAILED(content.document->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&pattern))) ||
      !pattern || FAILED(content.document->get_CurrentBoundingRectangle(&document)) ||
      !GetClientRect(root, &client)) return;

  POINT corners[] = {{client.left, client.top}, {client.right, client.bottom}};
  MapWindowPoints(root, nullptr, corners, 2);
  client = {corners[0].x, corners[0].y, corners[1].x, corners[1].y};
  const UINT dpi = GetDpiForWindow(root);
  if (dpi == 0) return;
  const auto scale = [dpi](int dips) { return MulDiv(dips, dpi, 96); };
  const RECT nearby_area = {caret.x - scale(360), caret.y - scale(240),
                            caret.x + scale(360), caret.y + scale(96)};
  RECT viewport, area;
  if (!IntersectRect(&viewport, &document, &client) ||
      !IntersectRect(&area, &viewport, &nearby_area)) return;

  wil::com_ptr_nothrow<IUIAutomationTextRangeArray> visible;
  int visible_count = 0;
  if (FAILED(pattern->GetVisibleRanges(&visible)) || !visible ||
      FAILED(visible->get_Length(&visible_count)) ||
      visible_count < 1 || visible_count > 16) return;
  std::vector<Range> visible_ranges;
  for (int i = 0; i < visible_count; ++i) {
    Range range;
    if (SUCCEEDED(visible->GetElement(i, &range)) && range) {
      visible_ranges.push_back(std::move(range));
    }
  }

  const auto deadline = Clock::now() + std::chrono::milliseconds(160);
  std::vector<VisibleLine> lines;
  // Prefer the column above the caret, then sample adjacent content columns.
  const auto sample = [&](int x, int y) {
    const POINT point = {caret.x + scale(x), caret.y + scale(y)};
    if (!PtInRect(&area, point) || PtInRect(&content.edit_bounds, point)) return;
    Range line;
    if (FAILED(pattern->RangeFromPoint(point, &line)) || !line ||
        FAILED(line->ExpandToEnclosingUnit(TextUnit_Line))) return;
    auto bounds = SingleRectangle(line);
    if (!bounds || point.y < bounds->top || point.y >= bounds->bottom) return;
    for (const auto& range : visible_ranges) {
      if (auto part = VisiblePart(line, range, pattern, area)) {
        if (std::none_of(lines.begin(), lines.end(), [&](const VisibleLine& known) {
              return EqualRect(&known.bounds, &part->bounds);
            })) lines.push_back(std::move(*part));
      }
    }
  };
  for (int x : {0, -120, 120, -280, 280}) {
    for (int y : {-16, -32, -48, -64, 16, 32, -80, -96, 48, -120, 64, -144, -168, -192, -224}) {
      if (Clock::now() >= deadline || !current()) break;
      sample(x, y);
    }
  }
  std::stable_sort(lines.begin(), lines.end(), [&](const VisibleLine& a, const VisibleLine& b) {
    return DistanceKey(a.bounds, caret) < DistanceKey(b.bounds, caret);
  });
  int count = 0;
  for (const auto& line : lines) {
    if (count == 2 || Clock::now() >= deadline || !current()) break;
    if (!IsClearBodyLine(uia, walker, root, content, pattern, line) || !may_read()) continue;
    wil::unique_bstr text;
    if (FAILED(line.range->GetText(kVisibleTextLimit, &text)) || !text) continue;
    std::wstring_view value(text.get(), SysStringLen(text.get()));
    const bool clipped = line.right_clipped || value.size() >= kVisibleTextLimit;
    if (value.size() > kVisibleTextLimit) value = value.substr(0, kVisibleTextLimit);
    while (!value.empty() && std::wstring_view(L"\r\n\u2028\u2029").find(value.back()) != value.npos) {
      value.remove_suffix(1);
    }
    if (value.find_first_not_of(L" \t\u3000") == value.npos ||
        value.find_first_of(L"\r\n\u2028\u2029\ufffc") != value.npos) continue;
    auto* captured = output.mutable_catj_caret_context();
    captured->set_version(1);
    auto* fragment = count++ == 0 ? captured->mutable_nearby_first()
                                 : captured->mutable_nearby_second();
    fragment->set_utf16le(reinterpret_cast<const char*>(value.data()),
                         value.size() * sizeof(wchar_t));
    fragment->set_left_clipped(line.left_clipped);
    fragment->set_right_clipped(clipped);
  }
}

}  // namespace

HWND CatjForegroundRoot(const commands::CatjCaptureAnchor& anchor) {
  if (!anchor.has_focus_window() ||
      anchor.focus_window() > (std::numeric_limits<uintptr_t>::max)()) return nullptr;
  const HWND focus = reinterpret_cast<HWND>(static_cast<uintptr_t>(anchor.focus_window()));
  const HWND root = GetAncestor(focus, GA_ROOT);
  DWORD process = 0;
  GUITHREADINFO info = {.cbSize = sizeof(GUITHREADINFO)};
  if (!root || root != GetForegroundWindow() || IsIconic(root) ||
      GetWindowThreadProcessId(focus, &process) != anchor.thread_id() ||
      process != anchor.process_id() || !GetGUIThreadInfo(anchor.thread_id(), &info) ||
      info.hwndFocus != focus || (info.flags & (GUI_INMENUMODE | GUI_INMOVESIZE))) return nullptr;
  return root;
}

CatjVisibleText::CatjVisibleText(
    IUIAutomation* automation, std::shared_ptr<std::atomic<uint64_t>> events)
    : automation_(automation), events_(std::move(events)) {}
CatjVisibleText::~CatjVisibleText() { Reset(); }

void CatjVisibleText::Reset() {
  if (edit_) automation_->RemoveAllEventHandlers();
  document_.reset();
  edit_.reset();
}

std::optional<CatjCaptureResult> CatjVisibleText::Capture(
    const commands::CatjCaptureAnchor& anchor, bool include_visible,
    bool new_target, const std::function<bool()>& current) {
  if (new_target) Reset();
  if (!current()) return std::nullopt;
  const HWND root = CatjForegroundRoot(anchor);
  wil::com_ptr_nothrow<IUIAutomationTreeWalker> walker;
  if (!root || FAILED(automation_->get_RawViewWalker(&walker)) || !walker) return std::nullopt;
  const auto content = FindFocusedContent(automation_.get(), walker.get(), root, anchor.process_id());
  if (!content || !current()) return std::nullopt;
  if (edit_ && (!SameElement(automation_.get(), content->edit, edit_) ||
                ((document_ || content->document) &&
                 !SameElement(automation_.get(), content->document, document_)))) {
    return std::nullopt;
  }
  if (!edit_) {
    edit_ = content->edit;
    document_ = content->document;
    const auto sink = Microsoft::WRL::Make<DocumentEvents>(events_);
    IUIAutomationElement* watched = document_ ? document_.get() : edit_.get();
    PROPERTYID properties[] = {UIA_BoundingRectanglePropertyId, UIA_IsOffscreenPropertyId,
                               UIA_IsPasswordPropertyId, UIA_ScrollVerticalScrollPercentPropertyId,
                               UIA_ScrollHorizontalScrollPercentPropertyId};
    // A partially registered reader cannot prove that a cached range is fresh.
    // Drop every subscription and retry even if the next target is identical.
    if (!sink || FAILED(automation_->AddFocusChangedEventHandler(nullptr, sink.Get())) ||
        FAILED(automation_->AddAutomationEventHandler(UIA_Text_TextChangedEventId,
            watched, TreeScope_Subtree, nullptr, sink.Get())) ||
        FAILED(automation_->AddStructureChangedEventHandler(
            watched, TreeScope_Subtree, nullptr, sink.Get())) ||
        FAILED(automation_->AddPropertyChangedEventHandlerNativeArray(
            watched, TreeScope_Subtree, nullptr, sink.Get(), properties,
            static_cast<int>(std::size(properties))))) {
      Reset();
      return std::nullopt;
    }
  }

  CatjCaptureResult result;
  result.caret = GetCaret(*content, anchor);
  result.text.set_input_field_type(commands::Context::NORMAL);
  const auto same_window = [&] {
    return current() && CatjForegroundRoot(anchor) == root;
  };
  const auto still_focused = [&] {
    Element focused;
    return same_window() &&
           SUCCEEDED(automation_->GetFocusedElement(&focused)) &&
           SameElement(automation_.get(), focused, edit_) &&
           !IsPassword(focused.get());
  };
  ReadField(*content, still_focused, result.text);
  if (include_visible && result.caret) {
    ReadVisible(automation_.get(), walker.get(), root, *content, *result.caret,
                same_window, still_focused, result.text);
  }
  const auto verified = FindFocusedContent(automation_.get(), walker.get(), root, anchor.process_id());
  if (!verified || !SameElement(automation_.get(), verified->edit, edit_) ||
      (document_ && !SameElement(automation_.get(), verified->document, document_)) ||
      !still_focused()) return std::nullopt;
  return result;
}

}  // namespace mozc::win32
