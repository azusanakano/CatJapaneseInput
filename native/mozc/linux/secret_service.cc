#include <libsecret/secret.h>
#include <sodium.h>

namespace {
constexpr SecretSchema kSchema = {
    "org.catj.InputHistory", SECRET_SCHEMA_NONE,
    {{"application", SECRET_SCHEMA_ATTRIBUTE_STRING}}};

// Keep the native API sizes in sync with rust/src/linux/storage.rs.
static_assert(crypto_secretbox_KEYBYTES == 32);
static_assert(crypto_secretbox_NONCEBYTES == 24);
static_assert(crypto_secretbox_MACBYTES == 16);
}  // namespace

// The Rust worker initializes libsodium, serializes key creation, and wipes
// the caller-owned buffer. Never prompt to unlock or replace a locked key.
extern "C" bool catj_secret_key(bool create, unsigned char* key) noexcept {
  g_autoptr(GError) error = nullptr;
  g_autoptr(SecretService) service = secret_service_get_sync(
      SECRET_SERVICE_OPEN_SESSION, nullptr, &error);
  if (!service) return false;
  g_autoptr(GHashTable) attrs = secret_attributes_build(
      &kSchema, "application", "CatJapaneseInput", nullptr);
  g_autolist(SecretItem) items = secret_service_search_sync(
      service, &kSchema, attrs,
      static_cast<SecretSearchFlags>(SECRET_SEARCH_ALL | SECRET_SEARCH_LOAD_SECRETS),
      nullptr, &error);
  if (error) return false;
  if (items) {
    auto* item = SECRET_ITEM(items->data);
    if (items->next || secret_item_get_locked(item)) return false;
    g_autoptr(SecretValue) value = secret_item_get_secret(item);
    if (!value) return false;
    gsize len = 0;
    const char* hex = secret_value_get(value, &len);
    return len == 2 * crypto_secretbox_KEYBYTES &&
           sodium_hex2bin(key, crypto_secretbox_KEYBYTES, hex, len, nullptr,
                          nullptr, nullptr) == 0;
  }
  if (!create) return false;
  g_autoptr(SecretCollection) collection = secret_collection_for_alias_sync(
      service, SECRET_COLLECTION_DEFAULT, SECRET_COLLECTION_NONE, nullptr, &error);
  if (!collection || secret_collection_get_locked(collection)) return false;
  crypto_secretbox_keygen(key);
  char hex[2 * crypto_secretbox_KEYBYTES + 1];
  sodium_bin2hex(hex, sizeof(hex), key, crypto_secretbox_KEYBYTES);
  g_autoptr(SecretValue) value = secret_value_new(hex, -1, "text/plain");
  sodium_memzero(hex, sizeof(hex));
  g_autoptr(SecretItem) item = secret_item_create_sync(
      collection, &kSchema, attrs, "CatJapaneseInput", value,
      SECRET_ITEM_CREATE_NONE, nullptr, &error);
  return item != nullptr;
}
