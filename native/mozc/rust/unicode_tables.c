// utf8proc's property structure contains compiler-specific bit fields.
// Read them with the very same C compiler that builds the vendored table.
#define UTF8PROC_STATIC
#include "../third_party/utf8proc/utf8proc.c"

#if UTF8PROC_VERSION_MAJOR != 2 || UTF8PROC_VERSION_MINOR != 11 || UTF8PROC_VERSION_PATCH != 3
#error Review Unicode table compatibility before updating utf8proc.
#endif

unsigned catj_unicode_properties(int32_t point) {
  const utf8proc_property_t *p = utf8proc_get_property(point);
  const unsigned mark = p->category == UTF8PROC_CATEGORY_MN ||
                        p->category == UTF8PROC_CATEGORY_MC ||
                        p->category == UTF8PROC_CATEGORY_ME;
  const unsigned canonical = p->decomp_seqindex != UINT16_MAX && !p->decomp_type;
  return mark | (canonical << 1) | ((p->combining_class != 0) << 2) |
         ((unsigned)p->comb_issecond << 3);
}
