#if defined(__linux__) && !defined(__ANDROID__)
#include <libsecret/secret.h>
#endif

#include "SecretStore.h"

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
#include "SecretServiceValue.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace {
const SecretSchema AsteriaSecretSchema = {
    "org.asteria.SecretStore",
    SECRET_SCHEMA_NONE,
    {
        { "identifier", SECRET_SCHEMA_ATTRIBUTE_STRING },
        { nullptr, static_cast<SecretSchemaAttributeType>(0) }
    }
};

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

QString errorMessage(const GError *error, const QString &fallback)
{
    return error ? QString::fromUtf8(error->message) : fallback;
}

bool validIdentifier(const QString &identifier)
{
    const QByteArray encoded = identifier.toUtf8();
    return !identifier.trimmed().isEmpty()
        && !identifier.contains(QChar::Null)
        && !encoded.isEmpty()
        && encoded.size() <= 512;
}

} // namespace

QList<SecretServiceCollectionInfo> SecretServiceStore::availableCollections(QString *error)
{
    if (error)
        error->clear();

    GError *serviceError = nullptr;
    SecretService *rawService = secret_service_get_sync(
        SECRET_SERVICE_NONE, nullptr, &serviceError);
    if (!rawService) {
        setError(error, errorMessage(
            serviceError, QStringLiteral("The system keyring service is unavailable")));
        if (serviceError)
            g_error_free(serviceError);
        return {};
    }

    // SecretCollection objects keep only a weak reference to their owning
    // SecretService. Keep the service alive until all collection proxies have
    // been inspected and released.
    std::unique_ptr<SecretService, decltype(&g_object_unref)> service(
        rawService, &g_object_unref);

    if (!secret_service_load_collections_sync(service.get(), nullptr, &serviceError)) {
        setError(error, errorMessage(
            serviceError, QStringLiteral("The system keyring collections could not be loaded")));
        if (serviceError)
            g_error_free(serviceError);
        return {};
    }
    if (serviceError)
        g_error_free(serviceError);

    GList *collections = secret_service_get_collections(service.get());
    QList<SecretServiceCollectionInfo> result;
    for (GList *entry = collections; entry; entry = entry->next) {
        auto *collection = SECRET_COLLECTION(entry->data);
        const char *objectPath = g_dbus_proxy_get_object_path(G_DBUS_PROXY(collection));
        gchar *label = secret_collection_get_label(collection);
        if (objectPath && *objectPath) {
            result.append({
                QString::fromUtf8(objectPath),
                QString::fromUtf8(label ? label : ""),
                secret_collection_get_locked(collection)
            });
        }
        g_free(label);
    }
    g_list_free_full(collections, g_object_unref);

    std::sort(result.begin(), result.end(),
              [](const SecretServiceCollectionInfo &left,
                 const SecretServiceCollectionInfo &right) {
                  if (left.label != right.label)
                      return left.label < right.label;
                  return left.objectPath < right.objectPath;
              });
    return result;
}

bool SecretServiceStore::setSecret(const QString &identifier,
                                   QByteArrayView secretValue,
                                   QByteArrayView unlockCredential,
                                   QString *error)
{
    if (error)
        error->clear();
    Q_UNUSED(unlockCredential)
    if (!validIdentifier(identifier)) {
        setError(error, QStringLiteral("The secret identifier is invalid"));
        return false;
    }

    QByteArray secretCopy(secretValue.data(), secretValue.size());
    QByteArray encoded;
    if (!SecretServiceValue::encodeBase64AndWipeInput(secretCopy, &encoded)) {
        setError(error, QStringLiteral("The system keyring secret could not be encoded"));
        return false;
    }
    const QByteArray id = identifier.toUtf8();
    GError *serviceError = nullptr;
    const gboolean stored = secret_password_store_sync(
        &AsteriaSecretSchema,
        SECRET_COLLECTION_DEFAULT,
        "Asteria XMPP secret",
        encoded.constData(),
        nullptr,
        &serviceError,
        "identifier", id.constData(),
        nullptr);
    SecretServiceValue::wipe(&encoded);

    if (!stored) {
        setError(error, errorMessage(serviceError,
                                     QStringLiteral("The system keyring rejected the secret")));
        if (serviceError)
            g_error_free(serviceError);
        return false;
    }
    if (serviceError)
        g_error_free(serviceError);
    return true;
}

bool SecretServiceStore::secret(const QString &identifier,
                                QByteArrayView unlockCredential,
                                QByteArray *value,
                                QString *error) const
{
    if (error)
        error->clear();
    Q_UNUSED(unlockCredential)
    if (!validIdentifier(identifier) || !value) {
        setError(error, QStringLiteral("A valid secret identifier and output are required"));
        return false;
    }
    value->clear();

    const QByteArray id = identifier.toUtf8();
    GHashTable *attributes = g_hash_table_new_full(
        g_str_hash, g_str_equal, g_free, g_free);
    g_hash_table_insert(attributes,
                        g_strdup("identifier"),
                        g_strdup(id.constData()));

    GError *serviceError = nullptr;
    SecretService *rawService = secret_service_get_sync(SECRET_SERVICE_NONE, nullptr,
                                                        &serviceError);
    if (!rawService) {
        setError(error, errorMessage(
            serviceError, QStringLiteral("The system keyring service is unavailable")));
        if (serviceError)
            g_error_free(serviceError);
        g_hash_table_unref(attributes);
        return false;
    }
    // SecretItem keeps only a weak reference to its owning SecretService.
    // Retain the service until every returned item has finished being used.
    std::unique_ptr<SecretService, decltype(&g_object_unref)> service(
        rawService, &g_object_unref);
    GList *items = secret_service_search_sync(
        service.get(),
        &AsteriaSecretSchema,
        attributes,
        static_cast<SecretSearchFlags>(SECRET_SEARCH_UNLOCK | SECRET_SEARCH_LOAD_SECRETS),
        nullptr,
        &serviceError);
    g_hash_table_unref(attributes);

    if (serviceError) {
        setError(error, errorMessage(serviceError,
                                     QStringLiteral("The system keyring lookup failed")));
        g_error_free(serviceError);
        if (items)
            g_list_free_full(items, g_object_unref);
        return false;
    }

    SecretItem *item = items ? SECRET_ITEM(items->data) : nullptr;
    if (!SecretServiceValue::matchingItemsAreUnlocked(
            item != nullptr, item && secret_item_get_locked(item), error)) {
        if (items)
            g_list_free_full(items, g_object_unref);
        return false;
    }

    SecretValue *storedValue = secret_item_get_secret(item);
    if (!storedValue) {
        if (!secret_item_load_secret_sync(item, nullptr, &serviceError)) {
            if (secret_item_get_locked(item)) {
                SecretServiceValue::matchingItemsAreUnlocked(true, true, error);
            } else {
                setError(error, errorMessage(
                    serviceError,
                    QStringLiteral("The system keyring could not load the secret")));
            }
            if (serviceError)
                g_error_free(serviceError);
            g_list_free_full(items, g_object_unref);
            return false;
        }
        storedValue = secret_item_get_secret(item);
    }

    if (!storedValue) {
        setError(error, QStringLiteral("The system keyring did not return the secret contents"));
        g_list_free_full(items, g_object_unref);
        return false;
    }

    // Re-check after loading to fail closed if the collection was locked
    // while the operation was in flight.
    if (secret_item_get_locked(item)) {
        secret_value_unref(storedValue);
        SecretServiceValue::matchingItemsAreUnlocked(true, true, error);
        g_list_free_full(items, g_object_unref);
        return false;
    }

    gsize storedSize = 0;
    const gchar *storedBytes = secret_value_get(storedValue, &storedSize);
    QByteArray encoded;
    if (storedSize > 0) {
        if (!storedBytes) {
            secret_value_unref(storedValue);
            g_list_free_full(items, g_object_unref);
            setError(error, QStringLiteral("The system keyring returned an invalid secret value"));
            return false;
        }
        encoded = QByteArray(storedBytes, static_cast<qsizetype>(storedSize));
    }
    secret_value_unref(storedValue);
    g_list_free_full(items, g_object_unref);

    QByteArray decoded;
    if (!SecretServiceValue::decodeBase64AndWipeInput(encoded, &decoded)) {
        setError(error, QStringLiteral("The system keyring entry has an invalid encoding"));
        return false;
    }

    *value = std::move(decoded);
    return true;
}

bool SecretServiceStore::removeSecret(const QString &identifier,
                                      QByteArrayView unlockCredential,
                                      QString *error)
{
    if (error)
        error->clear();
    Q_UNUSED(unlockCredential)
    if (!validIdentifier(identifier)) {
        setError(error, QStringLiteral("The secret identifier is invalid"));
        return false;
    }

    const QByteArray id = identifier.toUtf8();
    GHashTable *attributes = g_hash_table_new_full(
        g_str_hash, g_str_equal, g_free, g_free);
    g_hash_table_insert(attributes,
                        g_strdup("identifier"),
                        g_strdup(id.constData()));

    GError *serviceError = nullptr;
    SecretService *rawService = secret_service_get_sync(SECRET_SERVICE_NONE, nullptr,
                                                        &serviceError);
    if (!rawService) {
        setError(error, errorMessage(
            serviceError, QStringLiteral("The system keyring service is unavailable")));
        if (serviceError)
            g_error_free(serviceError);
        g_hash_table_unref(attributes);
        return false;
    }
    // Keep the service alive while SecretItem's weak service reference is used
    // by the per-item Delete calls below.
    std::unique_ptr<SecretService, decltype(&g_object_unref)> service(
        rawService, &g_object_unref);
    GList *items = secret_service_search_sync(
        service.get(),
        &AsteriaSecretSchema,
        attributes,
        static_cast<SecretSearchFlags>(SECRET_SEARCH_ALL | SECRET_SEARCH_UNLOCK),
        nullptr,
        &serviceError);
    g_hash_table_unref(attributes);

    if (serviceError) {
        setError(error, errorMessage(serviceError,
                                     QStringLiteral("The system keyring could not find the secret")));
        g_error_free(serviceError);
        if (items)
            g_list_free_full(items, g_object_unref);
        return false;
    }

    if (!items) {
        SecretServiceValue::matchingItemsAreUnlocked(false, false, error);
        return false;
    }

    // Check every matching item before deleting any of them. The Secret
    // Service may leave some matches locked if an unlock prompt is dismissed.
    for (GList *entry = items; entry; entry = entry->next) {
        auto *item = SECRET_ITEM(entry->data);
        if (!SecretServiceValue::matchingItemsAreUnlocked(
                true, secret_item_get_locked(item), error)) {
            g_list_free_full(items, g_object_unref);
            return false;
        }
    }

    // Recheck each item immediately before deletion. A collection can be
    // locked again after the search/unlock operation has completed.
    for (GList *entry = items; entry; entry = entry->next) {
        auto *item = SECRET_ITEM(entry->data);
        if (!SecretServiceValue::matchingItemsAreUnlocked(
                true, secret_item_get_locked(item), error)) {
            g_list_free_full(items, g_object_unref);
            return false;
        }

        if (!secret_item_delete_sync(item, nullptr, &serviceError)) {
            setError(error, errorMessage(
                serviceError,
                QStringLiteral("The system keyring could not remove the secret")));
            if (serviceError)
                g_error_free(serviceError);
            g_list_free_full(items, g_object_unref);
            return false;
        }
        if (serviceError) {
            g_error_free(serviceError);
            serviceError = nullptr;
        }
    }

    g_list_free_full(items, g_object_unref);
    return true;
}

#endif
