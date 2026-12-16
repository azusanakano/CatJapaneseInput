#include "win32/catj/visible_text.h"

#include <oleauto.h>
#include <wil/resource.h>
#include <wrl/implements.h>

#include <array>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace mozc::win32 {
namespace {

using Element = wil::com_ptr_nothrow<IUIAutomationElement>;
using Range = wil::com_ptr_nothrow<IUIAutomationTextRange>;
using Text = wil::com_ptr_nothrow<IUIAutomationTextPattern>;
constexpr auto kStart = TextPatternRangeEndpoint_Start;
constexpr auto kEnd = TextPatternRangeEndpoint_End;
constexpr int kMaxAncestors = 20;

// UIA owns ranges and strings. Rust receives bounds and borrows each BSTR
// for one call. The scan handle contains only geometry and range indices.
static_assert(sizeof(wchar_t) == 2);
extern "C" {
bool catj_capture_current(uint64_t generation, uint64_t epoch);
void catj_capture_invalidate();
void catj_capture_caret(void* result, POINT caret);
int catj_capture_limit(bool before);
void catj_capture_side(void* result, bool before, const wchar_t* text,
                       std::size_t size, bool clipped);
void catj_capture_line(void* result, const wchar_t* text, std::size_t size,
                       bool left_clipped, bool right_clipped);
bool catj_visible_rectangle(const double* values, RECT* out);
bool catj_visible_area(RECT document, RECT client, POINT caret, UINT dpi, RECT* out);
bool catj_visible_hits(RECT bounds, RECT edit, POINT* points);
POINT catj_visible_edge(RECT bounds, bool left);
bool catj_visible_clip(RECT bounds, RECT area, bool start, POINT* out);
void* catj_scan_begin(RECT area, RECT edit, POINT caret, UINT dpi);
void catj_scan_end(void* handle);
bool catj_scan_point(void* handle, POINT* point);
bool catj_scan_add(void* handle, RECT bounds);
bool catj_scan_active(const void* handle);
int catj_scan_next(void* handle, const void* result, std::size_t* index);
}

class DocumentEvents final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
    IUIAutomationFocusChangedEventHandler, IUIAutomationEventHandler,
    IUIAutomationStructureChangedEventHandler,
    IUIAutomationPropertyChangedEventHandler> {
 public:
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
    catj_capture_invalidate();
    return S_OK;
  }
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
  std::unique_ptr<SAFEARRAY, decltype(&SafeArrayDestroy)> rectangles(
      raw, SafeArrayDestroy);
  if (FAILED(result)) return std::nullopt;
  return CatjBoundingRectangle(rectangles.get());
}

std::optional<POINT> GetCaret(const FocusedContent& content,
                              const CatjCaptureTarget& target) {
  // TSF may supply a current position even when the provider has no caret
  // pattern. Validate it against the focused element before using it.
  if (target.has_caret && PtInRect(&content.edit_bounds, target.caret)) {
    return target.caret;
  }

  wil::com_ptr_nothrow<IUIAutomationTextPattern2> pattern;
  BOOL active = FALSE;
  Range caret;
  if (FAILED(content.edit->GetCurrentPatternAs(
          UIA_TextPattern2Id, IID_PPV_ARGS(&pattern))) ||
      !pattern || FAILED(pattern->GetCaretRange(&active, &caret)) ||
      !active || !caret) return std::nullopt;
  if (const auto rect = SingleRectangle(caret)) {
    const POINT point = catj_visible_edge(*rect, true);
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
      const POINT point = catj_visible_edge(*rect, use_left_edge);
      if (PtInRect(&content.edit_bounds, point)) return point;
    }
  }
  return std::nullopt;
}

void ReadFieldSide(const Range& field, const Range& composition, bool before,
                   const CatjTextAccess& access, void* result) {
  const int limit = catj_capture_limit(before);
  const auto anchor = before ? kStart : kEnd;
  const auto outside = before ? kEnd : kStart;
  int containment = 0;
  if (FAILED(composition->CompareEndpoints(anchor, field.get(), anchor, &containment)) ||
      (before ? containment < 0 : containment > 0)) return;
  Range side;
  if (FAILED(composition->Clone(&side)) || !side ||
      FAILED(side->MoveEndpointByRange(outside, composition.get(), anchor))) {
    return;
  }
  int moved = 0, remaining = 0;
  if (FAILED(side->MoveEndpointByUnit(
          anchor, TextUnit_Character, before ? -limit : limit, &moved)) ||
      FAILED(side->CompareEndpoints(anchor, field.get(), anchor, &remaining))) {
    return;
  }
  if (before ? remaining < 0 : remaining > 0) {
    if (FAILED(side->MoveEndpointByRange(anchor, field.get(), anchor))) {
      return;
    }
    remaining = 0;
  }
  wil::unique_bstr string;
  if (!access.Read(side.get(), limit + 1, &string)) return;
  catj_capture_side(result, before, string.get(), SysStringLen(string.get()), remaining != 0);
}

void ReadField(const FocusedContent& content, const CatjTextAccess& access,
               void* result) {
  wil::com_ptr_nothrow<IUIAutomationTextEditPattern> edit_pattern;
  Range composition, field;
  if (FAILED(content.edit->GetCurrentPatternAs(
          UIA_TextEditPatternId, IID_PPV_ARGS(&edit_pattern))) ||
      !edit_pattern || FAILED(edit_pattern->GetActiveComposition(&composition)) ||
      !composition || FAILED(edit_pattern->get_DocumentRange(&field)) || !field) return;
  int length = 0;
  if (FAILED(composition->CompareEndpoints(kStart, composition.get(), kEnd, &length)) ||
      length >= 0) return;
  ReadFieldSide(field, composition, true, access, result);
  if (access.current()) ReadFieldSide(field, composition, false, access, result);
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
    POINT point{};
    if (!catj_visible_clip(*initial, area, start, &point)) continue;
    Range edge;
    if (FAILED(pattern->RangeFromPoint(point, &edge)) || !edge ||
        !ClipEndpoint(result, edge, endpoint)) return std::nullopt;
  }
  const auto bounds = SingleRectangle(result.range);
  // The Rust scan rejects empty, duplicate and out-of-area rectangles.
  if (!bounds) return std::nullopt;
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
  const auto& bounds = line.bounds;
  std::array<POINT, 3> points{};
  if (!catj_visible_hits(bounds, content.edit_bounds, points.data())) return false;
  for (const auto point : points) {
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

void ReadVisible(IUIAutomation* uia, IUIAutomationTreeWalker* walker, HWND root,
                 const FocusedContent& content, POINT caret,
                 const CatjTextAccess& access, void* result) {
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
  RECT area{};
  if (!catj_visible_area(document, client, caret, dpi, &area)) return;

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

  std::unique_ptr<void, decltype(&catj_scan_end)> scan(
      catj_scan_begin(area, content.edit_bounds, caret, dpi), catj_scan_end);
  if (!scan) return;

  std::vector<VisibleLine> lines;
  POINT point{};
  while (catj_scan_point(scan.get(), &point) && access.current()) {
    Range line;
    if (FAILED(pattern->RangeFromPoint(point, &line)) || !line ||
        FAILED(line->ExpandToEnclosingUnit(TextUnit_Line))) continue;
    const auto bounds = SingleRectangle(line);
    if (!bounds || point.y < bounds->top || point.y >= bounds->bottom) continue;
    for (const auto& range : visible_ranges) {
      if (auto part = VisiblePart(line, range, pattern, area);
          part && catj_scan_add(scan.get(), part->bounds)) {
        lines.push_back(std::move(*part));
      }
    }
  }
  const CatjTextAccess body{
      [&] { return access.current() && catj_scan_active(scan.get()); },
      access.focused};
  std::size_t index = 0;
  while (const int limit = catj_scan_next(scan.get(), result, &index)) {
    if (!body.current() || index >= lines.size()) break;
    const auto& line = lines[index];
    if (!IsClearBodyLine(uia, walker, root, content, pattern, line)) continue;
    wil::unique_bstr text;
    if (!body.Read(line.range.get(), limit, &text) || !text) continue;
    catj_capture_line(result, text.get(), SysStringLen(text.get()),
                      line.left_clipped, line.right_clipped);
  }
}

}  // namespace

std::optional<RECT> CatjBoundingRectangle(SAFEARRAY* coordinates) {
  // SafeArrayGetElement copies the provider's element size into the destination.
  VARTYPE type = VT_EMPTY;
  LONG lower = 0, upper = 0;
  if (!coordinates || SafeArrayGetDim(coordinates) != 1 ||
      SafeArrayGetElemsize(coordinates) != sizeof(double) ||
      FAILED(SafeArrayGetVartype(coordinates, &type)) || type != VT_R8 ||
      FAILED(SafeArrayGetLBound(coordinates, 1, &lower)) ||
      FAILED(SafeArrayGetUBound(coordinates, 1, &upper)) ||
      static_cast<int64_t>(upper) - lower != 3) {
    return std::nullopt;
  }
  std::array<double, 4> values{};
  for (LONG i = 0; i < 4; ++i) {
    LONG index = lower + i;
    if (FAILED(SafeArrayGetElement(coordinates, &index, &values[i]))) {
      return std::nullopt;
    }
  }
  RECT bounds{};
  if (!catj_visible_rectangle(values.data(), &bounds)) return std::nullopt;
  return bounds;
}

HWND CatjForegroundRoot(const CatjCaptureTarget& target) {
  if (!target.window ||
      target.window > (std::numeric_limits<uintptr_t>::max)()) return nullptr;
  const HWND focus = reinterpret_cast<HWND>(static_cast<uintptr_t>(target.window));
  const HWND root = GetAncestor(focus, GA_ROOT);
  DWORD process = 0;
  GUITHREADINFO info = {.cbSize = sizeof(GUITHREADINFO)};
  if (!root || root != GetForegroundWindow() || IsIconic(root) ||
      GetWindowThreadProcessId(focus, &process) != target.thread ||
      process != target.process || !GetGUIThreadInfo(target.thread, &info) ||
      info.hwndFocus != focus || (info.flags & (GUI_INMENUMODE | GUI_INMOVESIZE))) return nullptr;
  return root;
}

CatjVisibleText::CatjVisibleText(IUIAutomation* automation) : automation_(automation) {}
CatjVisibleText::~CatjVisibleText() { Reset(); }

void CatjVisibleText::Reset() {
  if (edit_) automation_->RemoveAllEventHandlers();
  document_.reset();
  edit_.reset();
}

bool CatjVisibleText::Capture(const CatjCaptureTarget& target, uint64_t generation,
                              uint64_t epoch, bool new_target, void* result) {
  const auto current = [&] {
    return CatjHasLease(target) && catj_capture_current(generation, epoch);
  };
  if (new_target) Reset();
  if (!current()) return false;
  const HWND root = CatjForegroundRoot(target);
  wil::com_ptr_nothrow<IUIAutomationTreeWalker> walker;
  if (!root || FAILED(automation_->get_RawViewWalker(&walker)) || !walker) return false;
  const auto content = FindFocusedContent(automation_.get(), walker.get(), root, target.process);
  if (!content || !current()) return false;
  if (edit_ && (!SameElement(automation_.get(), content->edit, edit_) ||
                ((document_ || content->document) &&
                 !SameElement(automation_.get(), content->document, document_)))) {
    return false;
  }
  if (!edit_) {
    edit_ = content->edit;
    document_ = content->document;
    const auto sink = Microsoft::WRL::Make<DocumentEvents>();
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
      return false;
    }
  }

  const auto caret = GetCaret(*content, target);
  if (caret) catj_capture_caret(result, *caret);
  const CatjTextAccess access{
      [&] { return CatjForegroundRoot(target) == root && current(); },
      [&] {
        Element focused;
        return SUCCEEDED(automation_->GetFocusedElement(&focused)) &&
               SameElement(automation_.get(), focused, edit_) &&
               !IsPassword(focused.get());
      }
  };
  ReadField(*content, access, result);
  if (target.include_visible && caret && access.current()) {
    ReadVisible(automation_.get(), walker.get(), root, *content, *caret, access, result);
  }
  if (!access.current()) return false;
  const auto verified = FindFocusedContent(automation_.get(), walker.get(), root, target.process);
  if (!verified || !SameElement(automation_.get(), verified->edit, edit_) ||
      (document_ && !SameElement(automation_.get(), verified->document, document_)) ||
      !access.Verified()) return false;
  return true;
}

}  // namespace mozc::win32
