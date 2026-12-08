#if defined(__linux__) && !defined(__ANDROID__)
#include <gio/gio.h>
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
    GDBusConnection *connection =
        g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &serviceError);
    if (!connection) {
        setError(error, errorMessage(
            serviceError, QStringLiteral("The system keyring service is unavailable")));
        if (serviceError)
            g_error_free(serviceError);
        return {};
    }

    constexpr char ServiceBusName[] = "org.freedesktop.secrets";
    constexpr char ServicePath[] = "/org/freedesktop/secrets";
    constexpr char PropertiesInterface[] = "org.freedesktop.DBus.Properties";
    constexpr char ServiceInterface[] = "org.freedesktop.Secret.Service";
    constexpr char CollectionInterface[] = "org.freedesktop.Secret.Collection";

    // Ask the service for its collection object paths, then fetch each
    // collection's properties explicitly. This avoids relying on libsecret's
    // process-wide SecretCollection proxy cache when the caller only needs
    // discovery metadata rather than loaded item objects.
    GVariant *collectionsReply = g_dbus_connection_call_sync(
        connection,
        ServiceBusName,
        ServicePath,
        PropertiesInterface,
        "Get",
        g_variant_new("(ss)", ServiceInterface, "Collections"),
        G_VARIANT_TYPE("(v)"),
        G_DBUS_CALL_FLAGS_NONE,
        -1,
        nullptr,
        &serviceError);
    if (!collectionsReply) {
        setError(error, errorMessage(
            serviceError, QStringLiteral("The system keyring collections could not be loaded")));
        if (serviceError)
            g_error_free(serviceError);
        g_object_unref(connection);
        return {};
    }

    GVariant *boxedCollections = g_variant_get_child_value(collectionsReply, 0);
    GVariant *collectionPaths = g_variant_get_variant(boxedCollections);
    g_variant_unref(boxedCollections);
    g_variant_unref(collectionsReply);
    if (!g_variant_is_of_type(collectionPaths, G_VARIANT_TYPE("ao"))) {
        setError(error, QStringLiteral("The system keyring returned an invalid collection list"));
        g_variant_unref(collectionPaths);
        g_object_unref(connection);
        return {};
    }

    QList<SecretServiceCollectionInfo> result;
    GVariantIter iterator;
    const gchar *objectPath = nullptr;
    g_variant_iter_init(&iterator, collectionPaths);
    while (g_variant_iter_next(&iterator, "&o", &objectPath)) {
        GVariant *propertiesReply = g_dbus_connection_call_sync(
            connection,
            ServiceBusName,
            objectPath,
            PropertiesInterface,
            "GetAll",
            g_variant_new("(s)", CollectionInterface),
            G_VARIANT_TYPE("(a{sv})"),
            G_DBUS_CALL_FLAGS_NONE,
            -1,
            nullptr,
            &serviceError);
        if (!propertiesReply) {
            setError(error, errorMessage(
                serviceError,
                QStringLiteral("A system keyring collection could not be inspected")));
            if (serviceError)
                g_error_free(serviceError);
            result.clear();
            break;
        }

        GVariant *properties = g_variant_get_child_value(propertiesReply, 0);
        g_variant_unref(propertiesReply);
        GVariant *labelValue = g_variant_lookup_value(
            properties, "Label", G_VARIANT_TYPE_STRING);
        GVariant *lockedValue = g_variant_lookup_value(
            properties, "Locked", G_VARIANT_TYPE_BOOLEAN);
        if (!labelValue || !lockedValue) {
            setError(error, QStringLiteral(
                "A system keyring collection omitted its Label or Locked property"));
            if (labelValue)
                g_variant_unref(labelValue);
            if (lockedValue)
                g_variant_unref(lockedValue);
            g_variant_unref(properties);
            result.clear();
            break;
        }

        result.append({
            QString::fromUtf8(objectPath),
            QString::fromUtf8(g_variant_get_string(labelValue, nullptr)),
            g_variant_get_boolean(lockedValue)
        });
        g_variant_unref(labelValue);
        g_variant_unref(lockedValue);
        g_variant_unref(properties);
    }

    g_variant_unref(collectionPaths);
    g_object_unref(connection);
    if (error && !error->isEmpty())
        return {};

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
