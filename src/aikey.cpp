// libsecret first: glib names a struct member "signals", which Qt defines
// as a keyword.
#include <libsecret/secret.h>

#include "aikey.h"

namespace {

const SecretSchema *schema() {
    // DONT_MATCH_NAME: a key stored with secret-tool (generic schema) is
    // found too.
    // Value-initialised first, so the reserved members and the attribute
    // list's terminator are zero without being spelt out.
    static const SecretSchema s = [] {
        SecretSchema x{};
        x.name = "org.omarchy.calc.Key";
        x.flags = SECRET_SCHEMA_DONT_MATCH_NAME;
        x.attributes[0] = {"app", SECRET_SCHEMA_ATTRIBUTE_STRING};
        x.attributes[1] = {"key", SECRET_SCHEMA_ATTRIBUTE_STRING};
        return x;
    }();
    return &s;
}

} // namespace

namespace AiKey {

QString load() {
    GError *error = nullptr;
    gchar *secret = secret_password_lookup_sync(schema(), nullptr, &error, "app", "calc", "key", "openrouter", nullptr);
    if (error) {
        g_error_free(error);
        return {};
    }
    if (!secret)
        return {};
    const QString key = QString::fromUtf8(secret).trimmed();
    secret_password_free(secret);
    return key;
}

bool store(const QString &key) {
    GError *error = nullptr;
    gboolean ok;
    if (key.trimmed().isEmpty()) {
        secret_password_clear_sync(schema(), nullptr, &error, "app", "calc", "key", "openrouter", nullptr);
        ok = !error;
    } else {
        ok = secret_password_store_sync(schema(), SECRET_COLLECTION_DEFAULT, "Calc OpenRouter key",
                                        key.trimmed().toUtf8().constData(), nullptr, &error, "app", "calc", "key",
                                        "openrouter", nullptr);
    }
    if (error) {
        g_error_free(error);
        return false;
    }
    return ok;
}

} // namespace AiKey
