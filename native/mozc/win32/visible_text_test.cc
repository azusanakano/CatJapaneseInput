#include "visible_text.h"

#include <oleauto.h>

#include <cstdlib>
#include <iostream>
#include <memory>

namespace {

using mozc::win32::CatjBoundingRectangle;
using mozc::win32::CatjTextAccess;

void Check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

struct FakeRange {
  int reads = 0;
  int limit = 0;
  HRESULT result = S_OK;

  HRESULT GetText(int requested, BSTR*) {
    ++reads;
    limit = requested;
    return result;
  }
};

void TestReadPermission() {
  FakeRange range;
  BSTR text = nullptr;
  bool current = false;
  bool focused = false;
  bool revoke_on_focus_check = false;
  int checks = 0;
  const CatjTextAccess access{
      [&] { return current; },
      [&] {
        ++checks;
        if (revoke_on_focus_check) current = false;
        return focused;
      }};
  Check(!access.Read(&range, 513, &text) && checks == 0 && range.reads == 0,
        "a stale request must not contact the provider");
  current = true;
  Check(!access.Read(&range, 513, &text) && range.reads == 0,
        "do not read an unverified field");
  focused = true;
  revoke_on_focus_check = true;
  Check(!access.Read(&range, 513, &text) && range.reads == 0,
        "recheck the lease after a reentrant focus check");
  current = true;
  revoke_on_focus_check = false;
  Check(access.Read(&range, 513, &text) && range.reads == 1 && range.limit == 513,
        "forward the requested bound once for a verified field");
  range.result = E_FAIL;
  Check(!access.Read(&range, 128, &text) && range.reads == 2,
        "propagate a failed provider read");
}

using Array = std::unique_ptr<SAFEARRAY, decltype(&SafeArrayDestroy)>;

void TestBoundingRectangle() {
  Check(!CatjBoundingRectangle(nullptr), "missing array");
  SAFEARRAYBOUND dimensions[] = {{2, 0}, {2, 0}};
  Array matrix(SafeArrayCreate(VT_R8, 2, dimensions), SafeArrayDestroy);
  Check(matrix && !CatjBoundingRectangle(matrix.get()), "reject a matrix");
  for (const ULONG count : {3UL, 8UL}) {
    Array data(SafeArrayCreateVector(VT_R8, 0, count), SafeArrayDestroy);
    Check(data && !CatjBoundingRectangle(data.get()), "require exactly one rectangle");
  }

  // A nonzero lower bound and fractional coordinates are both valid in UIA.
  Array data(SafeArrayCreateVector(VT_R8, -2, 4), SafeArrayDestroy);
  Check(data != nullptr, "create coordinate array");
  double values[] = {-4.5, 2.25, 8.0, 4.5};
  for (LONG i = 0; i < 4; ++i) {
    LONG index = i - 2;
    Check(SUCCEEDED(SafeArrayPutElement(data.get(), &index, &values[i])), "set coordinate");
  }
  const auto bounds = CatjBoundingRectangle(data.get());
  Check(bounds && bounds->left == -5 && bounds->top == 2 &&
            bounds->right == 4 && bounds->bottom == 7,
        "preserve coordinates through outward rounding");
  data->cbElements = sizeof(float);
  const auto wrong_size = CatjBoundingRectangle(data.get());
  data->cbElements = sizeof(double);
  Check(!wrong_size, "reject a double array with a mismatched element size");

  // Even a same-size type whose bytes happen to encode a valid rectangle
  // must not be interpreted as doubles.
  Array integers(SafeArrayCreateVector(VT_I8, 0, 4), SafeArrayDestroy);
  Check(integers != nullptr, "create integer array");
  for (LONG i = 0; i < 4; ++i) {
    Check(SUCCEEDED(SafeArrayPutElement(integers.get(), &i, &values[i])), "set integer bytes");
  }
  Check(!CatjBoundingRectangle(integers.get()), "reject non-double coordinates");
}

}  // namespace

int main() {
  TestReadPermission();
  TestBoundingRectangle();
}
