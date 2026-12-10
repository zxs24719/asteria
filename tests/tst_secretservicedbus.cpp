#include "SecretStore.h"

#include <QByteArray>
#include <QMap>
#include <QTest>

// GLib's GDBus introspection structs expose a member named "signals".
// Qt defines that token as a keyword-like macro, so shield GLib's headers.
#pragma push_macro("signals")
#undef signals
#include <gio/gio.h>
#pragma pop_macro("signals")

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

namespace {

constexpr char ServicePath[] = "/org/freedesktop/secrets";
constexpr char SessionPath[] = "/org/freedesktop/secrets/session/test";
constexpr char ItemPath[] = "/org/freedesktop/secrets/collection/test/1";
constexpr char SecondItemPath[] = "/org/freedesktop/secrets/collection/test/2";
constexpr char PromptPath[] = "/org/freedesktop/secrets/prompt/test";
constexpr char DefaultCollectionPath[] = "/org/freedesktop/secrets/collection/default";
constexpr char PrivateCollectionPath[] = "/org/freedesktop/secrets/collection/private";
constexpr char ServiceInterface[] = "org.freedesktop.Secret.Service";
constexpr char CollectionInterface[] = "org.freedesktop.Secret.Collection";
constexpr char SessionInterface[] = "org.freedesktop.Secret.Session";
constexpr char ItemInterface[] = "org.freedesktop.Secret.Item";
constexpr char PromptInterface[] = "org.freedesktop.Secret.Prompt";
constexpr char SecretIdentifier[] = "dbus-test/account/password";

const char IntrospectionXml[] = R"XML(
<node>
  <interface name="org.freedesktop.Secret.Service">
    <method name="ReadAlias">
      <arg name="name" type="s" direction="in"/>
      <arg name="collection" type="o" direction="out"/>
    </method>
    <method name="OpenSession">
      <arg name="algorithm" type="s" direction="in"/>
      <arg name="input" type="v" direction="in"/>
      <arg name="output" type="v" direction="out"/>
      <arg name="result" type="o" direction="out"/>
    </method>
    <method name="GetSecrets">
      <arg name="items" type="ao" direction="in"/>
      <arg name="session" type="o" direction="in"/>
      <arg name="secrets" type="a{o(oayays)}" direction="out"/>
    </method>
    <method name="Unlock">
      <arg name="objects" type="ao" direction="in"/>
      <arg name="unlocked" type="ao" direction="out"/>
      <arg name="prompt" type="o" direction="out"/>
    </method>
    <property name="Collections" type="ao" access="read"/>
  </interface>
  <interface name="org.freedesktop.Secret.Session">
    <method name="Close"/>
  </interface>
  <interface name="org.freedesktop.Secret.Collection">
    <method name="SearchItems">
      <arg name="attributes" type="a{ss}" direction="in"/>
      <arg name="results" type="ao" direction="out"/>
    </method>
    <method name="CreateItem">
      <arg name="properties" type="a{sv}" direction="in"/>
      <arg name="secret" type="(oayays)" direction="in"/>
      <arg name="replace" type="b" direction="in"/>
      <arg name="item" type="o" direction="out"/>
      <arg name="prompt" type="o" direction="out"/>
    </method>
    <property name="Items" type="ao" access="read"/>
    <property name="Label" type="s" access="read"/>
    <property name="Locked" type="b" access="read"/>
    <property name="Created" type="t" access="read"/>
    <property name="Modified" type="t" access="read"/>
  </interface>
  <interface name="org.freedesktop.Secret.Item">
    <method name="GetSecret">
      <arg name="session" type="o" direction="in"/>
      <arg name="secret" type="(oayays)" direction="out"/>
    </method>
    <method name="Delete">
      <arg name="prompt" type="o" direction="out"/>
    </method>
    <property name="Attributes" type="a{ss}" access="read"/>
    <property name="Label" type="s" access="read"/>
    <property name="Locked" type="b" access="read"/>
    <property name="Created" type="t" access="read"/>
    <property name="Modified" type="t" access="read"/>
  </interface>
  <interface name="org.freedesktop.Secret.Prompt">
    <method name="Prompt">
      <arg name="window-id" type="s" direction="in"/>
    </method>
    <method name="Dismiss"/>
    <signal name="Completed">
      <arg name="dismissed" type="b"/>
      <arg name="result" type="v"/>
    </signal>
  </interface>
</node>
)XML";

void runWorkerWhileDispatchingDbus(const std::function<void()> &operation)
{
    std::atomic_bool finished = false;
    std::thread worker([&operation, &finished] {
        operation();
        finished.store(true, std::memory_order_release);
    });

    // The mock service is registered on this thread's default GLib context.
    // The blocking libsecret operation runs on a worker, while this loop
    // dispatches the mock service's D-Bus method/property callbacks.
    while (!finished.load(std::memory_order_acquire)) {
        g_main_context_iteration(nullptr, FALSE);
        if (!finished.load(std::memory_order_acquire))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    worker.join();
}

class SecretServiceDbusMock final
{
public:
    explicit SecretServiceDbusMock(const char *busAddress,
                                   bool dropOwnerOnAliasResolution = false,
                                   bool lockSecondItemDuringFirstDelete = false,
                                   bool lockItemDuringGetSecret = false,
                                   bool provideUnlockedSecret = false)
        : m_dropOwnerOnAliasResolution(dropOwnerOnAliasResolution),
          m_lockSecondItemDuringFirstDelete(lockSecondItemDuringFirstDelete),
          m_lockItemDuringGetSecret(lockItemDuringGetSecret),
          m_provideUnlockedSecret(provideUnlockedSecret)
    {
        GError *error = nullptr;
        m_connection = g_dbus_connection_new_for_address_sync(
            busAddress,
            static_cast<GDBusConnectionFlags>(
                G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT
                | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
            nullptr,
            nullptr,
            &error);
        if (!m_connection) {
            setStartError(error, QStringLiteral("Could not connect mock Secret Service to test bus"));
            return;
        }
        g_dbus_connection_set_exit_on_close(m_connection, FALSE);

        GVariant *nameReply = g_dbus_connection_call_sync(
            m_connection,
            "org.freedesktop.DBus",
            "/org/freedesktop/DBus",
            "org.freedesktop.DBus",
            "RequestName",
            g_variant_new("(su)", "org.freedesktop.secrets", 0u),
            G_VARIANT_TYPE("(u)"),
            G_DBUS_CALL_FLAGS_NONE,
            -1,
            nullptr,
            &error);
        if (!nameReply) {
            setStartError(error, QStringLiteral("Could not own the Secret Service bus name"));
            return;
        }
        guint32 nameResult = 0;
        g_variant_get(nameReply, "(u)", &nameResult);
        g_variant_unref(nameReply);
        if (nameResult != 1u && nameResult != 4u) {
            m_startError = QStringLiteral("The test bus did not grant the Secret Service name");
            return;
        }

        m_nodeInfo = g_dbus_node_info_new_for_xml(IntrospectionXml, &error);
        if (!m_nodeInfo) {
            setStartError(error, QStringLiteral("Could not parse mock Secret Service introspection"));
            return;
        }

        m_serviceRegistration = registerObject(ServicePath, ServiceInterface, &error);
        if (!m_serviceRegistration) {
            setStartError(error, QStringLiteral("Could not register mock Secret Service object"));
            return;
        }
        m_sessionRegistration = registerObject(SessionPath, SessionInterface, &error);
        if (!m_sessionRegistration) {
            setStartError(error, QStringLiteral("Could not register mock Secret Service session object"));
            return;
        }
        m_itemRegistration = registerObject(ItemPath, ItemInterface, &error);
        if (!m_itemRegistration) {
            setStartError(error, QStringLiteral("Could not register mock Secret Item object"));
            return;
        }
        // Keep both item paths available while the same service owner remains
        // alive for the complete test process. Individual tests select one or
        // both paths by resetting the mock scenario.
        m_secondItemRegistration = registerObject(SecondItemPath, ItemInterface, &error);
        if (!m_secondItemRegistration) {
            setStartError(error, QStringLiteral("Could not register second mock Secret Item object"));
            return;
        }
        m_promptRegistration = registerObject(PromptPath, PromptInterface, &error);
        if (!m_promptRegistration) {
            setStartError(error, QStringLiteral("Could not register mock Secret Prompt object"));
            return;
        }
        m_defaultCollectionRegistration =
            registerObject(DefaultCollectionPath, CollectionInterface, &error);
        if (!m_defaultCollectionRegistration) {
            setStartError(error, QStringLiteral("Could not register default mock collection"));
            return;
        }
        m_privateCollectionRegistration =
            registerObject(PrivateCollectionPath, CollectionInterface, &error);
        if (!m_privateCollectionRegistration) {
            setStartError(error, QStringLiteral("Could not register private mock collection"));
            return;
        }
    }

    ~SecretServiceDbusMock()
    {
        if (m_connection && !g_dbus_connection_is_closed(m_connection)) {
            if (m_serviceRegistration)
                g_dbus_connection_unregister_object(m_connection, m_serviceRegistration);
            if (m_sessionRegistration)
                g_dbus_connection_unregister_object(m_connection, m_sessionRegistration);
            if (m_itemRegistration)
                g_dbus_connection_unregister_object(m_connection, m_itemRegistration);
            if (m_secondItemRegistration)
                g_dbus_connection_unregister_object(m_connection, m_secondItemRegistration);
            for (const guint registration : m_additionalItemRegistrations)
                g_dbus_connection_unregister_object(m_connection, registration);
            if (m_promptRegistration)
                g_dbus_connection_unregister_object(m_connection, m_promptRegistration);
            if (m_defaultCollectionRegistration)
                g_dbus_connection_unregister_object(m_connection, m_defaultCollectionRegistration);
            if (m_privateCollectionRegistration)
                g_dbus_connection_unregister_object(m_connection, m_privateCollectionRegistration);

            // Closing synchronously on this thread can deadlock because it
            // also dispatches the mock service's D-Bus callbacks. Closing only
            // asynchronously and immediately dropping the last reference can
            // leave teardown waiting on queued CreateItem/property traffic.
            // Close on a worker while this thread continues dispatching the
            // GLib context that owns the registered mock object callbacks.
            std::atomic_bool closeFinished = false;
            GError *closeError = nullptr;
            std::thread closeWorker([this, &closeFinished, &closeError] {
                g_dbus_connection_close_sync(m_connection, nullptr, &closeError);
                closeFinished.store(true, std::memory_order_release);
            });
            while (!closeFinished.load(std::memory_order_acquire)) {
                g_main_context_iteration(nullptr, FALSE);
                if (!closeFinished.load(std::memory_order_acquire))
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            closeWorker.join();
            if (closeError) {
                g_warning("Could not close mock Secret Service connection cleanly: %s",
                          closeError->message);
                g_error_free(closeError);
            }
        }
        if (m_connection)
            g_object_unref(m_connection);
        if (m_nodeInfo)
            g_dbus_node_info_unref(m_nodeInfo);
    }

    bool isReady() const { return m_startError.isEmpty() && m_connection != nullptr; }
    QString startError() const { return m_startError; }
    int defaultCollectionItemsReads() const { return m_defaultCollectionItemsReads; }
    int privateCollectionItemsReads() const { return m_privateCollectionItemsReads; }
    int defaultCollectionSearchCalls() const { return m_defaultCollectionSearchCalls; }
    int privateCollectionSearchCalls() const { return m_privateCollectionSearchCalls; }
    int unlockCalls() const { return m_unlockCalls; }
    int promptCalls() const { return m_promptCalls; }
    int deleteCalls() const { return m_deleteCalls; }
    int openSessionCalls() const { return m_openSessionCalls; }
    int unsupportedSessionRequests() const { return m_unsupportedSessionRequests; }
    int plainSessionRequests() const { return m_plainSessionRequests; }
    int getSecretsCalls() const { return m_getSecretsCalls; }
    int getSecretCalls() const { return m_getSecretCalls; }
    int createItemCalls() const { return m_createItemCalls; }
    QByteArray lastGetSecretItemPath() const { return m_lastGetSecretItemPath; }
    QByteArray lastDeletedItemPath() const { return m_lastDeletedItemPath; }
    QByteArray lastCreateItemCollectionPath() const { return m_lastCreateItemCollectionPath; }
    QByteArray secondItemPathForTest() const { return m_secondItemPath; }

    void reset(bool dropOwnerOnAliasResolution = false,
               bool lockSecondItemDuringFirstDelete = false,
               bool lockItemDuringGetSecret = false,
               bool provideUnlockedSecret = false,
               bool placeItemInPrivateCollection = false,
               bool privateCollectionLocked = true,
               bool dismissPrompts = true)
    {
        ++m_scenarioNumber;
        m_itemPath = QByteArray("/org/freedesktop/secrets/collection/test/item_")
            + QByteArray::number(m_scenarioNumber);
        m_secondItemPath = QByteArray("/org/freedesktop/secrets/collection/test/second_")
            + QByteArray::number(m_scenarioNumber);

        GError *registrationError = nullptr;
        const guint itemRegistration =
            registerObject(m_itemPath.constData(), ItemInterface, &registrationError);
        if (!itemRegistration) {
            setStartError(registrationError,
                          QStringLiteral("Could not register scenario Secret Item object"));
            return;
        }
        m_additionalItemRegistrations.push_back(itemRegistration);

        const guint secondItemRegistration =
            registerObject(m_secondItemPath.constData(), ItemInterface, &registrationError);
        if (!secondItemRegistration) {
            setStartError(registrationError,
                          QStringLiteral("Could not register second scenario Secret Item object"));
            return;
        }
        m_additionalItemRegistrations.push_back(secondItemRegistration);

        m_dropOwnerOnAliasResolution = dropOwnerOnAliasResolution;
        m_lockSecondItemDuringFirstDelete = lockSecondItemDuringFirstDelete;
        m_lockItemDuringGetSecret = lockItemDuringGetSecret;
        m_provideUnlockedSecret = provideUnlockedSecret;
        m_placeItemInPrivateCollection = placeItemInPrivateCollection;
        m_privateCollectionLocked = privateCollectionLocked;
        m_dismissPrompts = dismissPrompts;
        m_itemLockedDuringGetSecret = false;
        m_lastGetSecretItemPath.clear();
        m_lastDeletedItemPath.clear();
        m_lastCreateItemCollectionPath.clear();
        m_lockedItemPath.clear();
        m_defaultCollectionItemsReads = 0;
        m_privateCollectionItemsReads = 0;
        m_defaultCollectionSearchCalls = 0;
        m_privateCollectionSearchCalls = 0;
        m_unlockCalls = 0;
        m_promptCalls = 0;
        m_deleteCalls = 0;
        m_openSessionCalls = 0;
        m_unsupportedSessionRequests = 0;
        m_plainSessionRequests = 0;
        m_getSecretsCalls = 0;
        m_getSecretCalls = 0;
        m_createItemCalls = 0;
    }

private:
    static const GDBusInterfaceVTable &interfaceVTable()
    {
        static const GDBusInterfaceVTable table = {
            &SecretServiceDbusMock::methodCall,
            &SecretServiceDbusMock::getProperty,
            nullptr,
            {nullptr}
        };
        return table;
    }

    guint registerObject(const char *path, const char *interfaceName, GError **error)
    {
        GDBusInterfaceInfo *interfaceInfo =
            g_dbus_node_info_lookup_interface(m_nodeInfo, interfaceName);
        if (!interfaceInfo) {
            g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_INTERFACE,
                        "The mock interface %s is missing", interfaceName);
            return 0;
        }

        return g_dbus_connection_register_object(
            m_connection, path, interfaceInfo, &interfaceVTable(), this, nullptr, error);
    }

    void setStartError(GError *error, const QString &fallback)
    {
        m_startError = error ? QString::fromUtf8(error->message) : fallback;
        if (error)
            g_error_free(error);
    }

    struct PromptCompletion
    {
        GDBusConnection *connection = nullptr;
        bool dismissed = true;
    };

    static gboolean emitPromptCompletion(gpointer userData)
    {
        std::unique_ptr<PromptCompletion> completion(
            static_cast<PromptCompletion *>(userData));
        GVariantBuilder resultBuilder;
        g_variant_builder_init(&resultBuilder, G_VARIANT_TYPE("ao"));
        if (!completion->dismissed)
            g_variant_builder_add(&resultBuilder, "o", PrivateCollectionPath);
        GVariant *result = g_variant_new_variant(g_variant_builder_end(&resultBuilder));
        GError *error = nullptr;
        g_dbus_connection_emit_signal(
            completion->connection,
            nullptr,
            PromptPath,
            PromptInterface,
            "Completed",
            g_variant_new("(b@v)", completion->dismissed, result),
            &error);
        g_clear_error(&error);
        g_object_unref(completion->connection);
        return G_SOURCE_REMOVE;
    }

    static gboolean completeDeferredDelete(gpointer userData)
    {
        auto *invocation = G_DBUS_METHOD_INVOCATION(userData);
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(o)", "/"));
        g_object_unref(invocation);
        return G_SOURCE_REMOVE;
    }

    static GVariant *secretReply(GVariant *methodParameters)
    {
        // GetSecrets must echo the exact session and item object paths supplied
        // by libsecret. Its session may be cached and reused across operations.
        GVariant *requestedItems = g_variant_get_child_value(methodParameters, 0);
        GVariant *session = g_variant_get_child_value(methodParameters, 1);
        const gchar *sessionPath = g_variant_get_string(session, nullptr);

        GVariantBuilder secrets;
        g_variant_builder_init(&secrets, G_VARIANT_TYPE("a{o(oayays)}"));
        GVariantIter iterator;
        g_variant_iter_init(&iterator, requestedItems);
        const gchar *itemPath = nullptr;
        while (g_variant_iter_next(&iterator, "&o", &itemPath)) {
            // The fixture stores the Base64 encoding of the byte string "secret".
            constexpr char EncodedSecret[] = "c2VjcmV0";
            GVariant *parameters = g_variant_new_fixed_array(
                G_VARIANT_TYPE_BYTE, nullptr, 0, sizeof(guint8));
            GVariant *value = g_variant_new_fixed_array(
                G_VARIANT_TYPE_BYTE, EncodedSecret, sizeof(EncodedSecret) - 1, sizeof(guint8));
            GVariant *secret = g_variant_new(
                "(o@ay@ays)", sessionPath, parameters, value, "text/plain");
            g_variant_builder_add(&secrets, "{o@(oayays)}", itemPath, secret);
        }

        g_variant_unref(session);
        g_variant_unref(requestedItems);
        return g_variant_new("(@a{o(oayays)})", g_variant_builder_end(&secrets));
    }

    static GVariant *secretItemReply(GVariant *parameters, const gchar *itemPath)
    {
        const gchar *sessionPath = nullptr;
        g_variant_get(parameters, "(&o)", &sessionPath);

        // Both collections intentionally contain the same identifier but
        // different values, making collection scoping observable in tests.
        constexpr char DefaultEncodedSecret[] = "c2VjcmV0";
        constexpr char PrivateEncodedSecret[] = "cHJpdmF0ZSBzZWNyZXQ=";
        constexpr char PrivateItemPrefix[] =
            "/org/freedesktop/secrets/collection/test/second_";
        const char *encodedSecret = g_str_has_prefix(itemPath, PrivateItemPrefix)
                                        ? PrivateEncodedSecret
                                        : DefaultEncodedSecret;
        const gsize encodedSize = strlen(encodedSecret);
        GVariant *secretParameters = g_variant_new_fixed_array(
            G_VARIANT_TYPE_BYTE, nullptr, 0, sizeof(guint8));
        GVariant *value = g_variant_new_fixed_array(
            G_VARIANT_TYPE_BYTE, encodedSecret, encodedSize, sizeof(guint8));
        GVariant *secret = g_variant_new(
            "(o@ay@ays)", sessionPath, secretParameters, value, "text/plain");
        return g_variant_new("(@(oayays))", secret);
    }

    static gboolean completeDeferredGetSecret(gpointer userData)
    {
        auto *invocation = G_DBUS_METHOD_INVOCATION(userData);
        g_dbus_method_invocation_return_value(
            invocation, secretItemReply(g_dbus_method_invocation_get_parameters(invocation),
                                        g_dbus_method_invocation_get_object_path(invocation)));
        g_object_unref(invocation);
        return G_SOURCE_REMOVE;
    }

    static void methodCall(GDBusConnection *connection,
                           const gchar *,
                           const gchar *objectPath,
                           const gchar *interfaceName,
                           const gchar *methodName,
                           GVariant *methodParameters,
                           GDBusMethodInvocation *invocation,
                           gpointer userData)
    {
        auto *self = static_cast<SecretServiceDbusMock *>(userData);

        if (g_str_equal(interfaceName, SessionInterface)
            && g_str_equal(methodName, "Close")) {
            g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));
            return;
        }

        if (g_str_equal(interfaceName, ServiceInterface)
            && g_str_equal(methodName, "ReadAlias")) {
            if (self->m_dropOwnerOnAliasResolution) {
                self->m_dropOwnerOnAliasResolution = false;
                // Deliberately drop the provider connection while resolving the
                // default collection. The client must receive a provider error.
                g_dbus_connection_close(connection, nullptr, nullptr, nullptr);
                return;
            }

            const gchar *alias = nullptr;
            g_variant_get(methodParameters, "(&s)", &alias);
            if (!g_str_equal(alias, "default")) {
                g_dbus_method_invocation_return_error(
                    invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_OBJECT,
                    "The requested collection alias is not available");
                return;
            }
            g_dbus_method_invocation_return_value(
                invocation, g_variant_new("(o)", DefaultCollectionPath));
            return;
        }

        if (g_str_equal(interfaceName, ServiceInterface)
            && g_str_equal(methodName, "OpenSession")) {
            ++self->m_openSessionCalls;
            GVariant *algorithmValue = g_variant_get_child_value(methodParameters, 0);
            const gchar *algorithm = g_variant_get_string(algorithmValue, nullptr);
            if (!g_str_equal(algorithm, "plain")) {
                // libsecret first negotiates its AES transfer algorithm. The
                // fixture intentionally supports only the interoperable plain
                // algorithm, so it must reject AES with the protocol's
                // NotSupported error and let libsecret retry with "plain".
                ++self->m_unsupportedSessionRequests;
                g_variant_unref(algorithmValue);
                g_dbus_method_invocation_return_error(
                    invocation, G_DBUS_ERROR, G_DBUS_ERROR_NOT_SUPPORTED,
                    "The test Secret Service supports only the plain session algorithm");
                return;
            }

            ++self->m_plainSessionRequests;
            g_variant_unref(algorithmValue);
            // The plain transfer algorithm has empty-string input and output.
            g_dbus_method_invocation_return_value(
                invocation, g_variant_new("(vo)", g_variant_new_string(""), SessionPath));
            return;
        }

        if (g_str_equal(interfaceName, ServiceInterface)
            && g_str_equal(methodName, "GetSecrets")) {
            ++self->m_getSecretsCalls;
            g_dbus_method_invocation_return_value(invocation, secretReply(methodParameters));
            return;
        }

        if (g_str_equal(interfaceName, ItemInterface)
            && g_str_equal(methodName, "GetSecret")) {
            ++self->m_getSecretCalls;
            self->m_lastGetSecretItemPath = QByteArray(objectPath);
            if (self->m_lockItemDuringGetSecret && !self->m_itemLockedDuringGetSecret) {
                self->m_itemLockedDuringGetSecret = true;

                GVariantBuilder changedProperties;
                GVariantBuilder invalidatedProperties;
                g_variant_builder_init(&changedProperties, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&changedProperties, "{sv}", "Locked",
                                      g_variant_new_boolean(TRUE));
                g_variant_builder_init(&invalidatedProperties, G_VARIANT_TYPE("as"));
                GError *signalError = nullptr;
                const gboolean emitted = g_dbus_connection_emit_signal(
                    connection,
                    nullptr,
                    self->m_itemPath.constData(),
                    "org.freedesktop.DBus.Properties",
                    "PropertiesChanged",
                    g_variant_new("(s@a{sv}@as)",
                                  ItemInterface,
                                  g_variant_builder_end(&changedProperties),
                                  g_variant_builder_end(&invalidatedProperties)),
                    &signalError);
                if (!emitted) {
                    g_dbus_method_invocation_return_gerror(invocation, signalError);
                    g_clear_error(&signalError);
                    return;
                }
                if (!g_dbus_connection_flush_sync(connection, nullptr, &signalError)) {
                    if (signalError) {
                        g_dbus_method_invocation_return_gerror(invocation, signalError);
                        g_clear_error(&signalError);
                    } else {
                        g_dbus_method_invocation_return_error(
                            invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                            "Could not flush the mock retrieval lock transition");
                    }
                    return;
                }

                // Allow libsecret's item proxy to process the lock change
                // before the GetSecret reply arrives.
                g_timeout_add(50, &SecretServiceDbusMock::completeDeferredGetSecret,
                              g_object_ref(invocation));
                return;
            }
            g_dbus_method_invocation_return_value(
                invocation, secretItemReply(methodParameters, objectPath));
            return;
        }

        if (g_str_equal(interfaceName, ServiceInterface)
            && g_str_equal(methodName, "Unlock")) {
            ++self->m_unlockCalls;
            GVariant *requestedObjects = g_variant_get_child_value(methodParameters, 0);
            GVariantBuilder unlocked;
            g_variant_builder_init(&unlocked, G_VARIANT_TYPE("ao"));
            bool hasLockedObject = false;
            GVariantIter iterator;
            const gchar *requestedPath = nullptr;
            g_variant_iter_init(&iterator, requestedObjects);
            while (g_variant_iter_next(&iterator, "&o", &requestedPath)) {
                bool locked = false;
                if (g_str_equal(requestedPath, PrivateCollectionPath)) {
                    locked = self->m_privateCollectionLocked;
                } else if (g_str_equal(requestedPath, self->m_itemPath.constData())
                           || g_str_equal(requestedPath, self->m_secondItemPath.constData())) {
                    if (self->m_lockItemDuringGetSecret || self->m_provideUnlockedSecret) {
                        locked = self->m_itemLockedDuringGetSecret;
                    } else if (self->m_lockSecondItemDuringFirstDelete) {
                        locked = !self->m_lockedItemPath.isEmpty()
                            && self->m_lockedItemPath == QByteArray(requestedPath);
                    } else {
                        locked = true;
                    }
                }

                if (locked)
                    hasLockedObject = true;
                else
                    g_variant_builder_add(&unlocked, "o", requestedPath);
            }
            g_variant_unref(requestedObjects);
            g_dbus_method_invocation_return_value(
                invocation,
                g_variant_new("(@aoo)",
                              g_variant_builder_end(&unlocked),
                              hasLockedObject ? PromptPath : "/"));
            return;
        }

        if (g_str_equal(interfaceName, PromptInterface)
            && g_str_equal(methodName, "Prompt")) {
            ++self->m_promptCalls;
            g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));

            if (!self->m_dismissPrompts) {
                self->m_privateCollectionLocked = false;
                GVariantBuilder changedProperties;
                GVariantBuilder invalidatedProperties;
                g_variant_builder_init(&changedProperties, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&changedProperties, "{sv}", "Locked",
                                      g_variant_new_boolean(FALSE));
                g_variant_builder_init(&invalidatedProperties, G_VARIANT_TYPE("as"));
                GError *signalError = nullptr;
                const gboolean emitted = g_dbus_connection_emit_signal(
                    connection, nullptr, PrivateCollectionPath,
                    "org.freedesktop.DBus.Properties", "PropertiesChanged",
                    g_variant_new("(s@a{sv}@as)", CollectionInterface,
                                  g_variant_builder_end(&changedProperties),
                                  g_variant_builder_end(&invalidatedProperties)),
                    &signalError);
                if (!emitted) {
                    g_clear_error(&signalError);
                    return;
                }
                if (!g_dbus_connection_flush_sync(connection, nullptr, &signalError)) {
                    g_clear_error(&signalError);
                    return;
                }
            }

            auto *completion = new PromptCompletion{
                G_DBUS_CONNECTION(g_object_ref(connection)),
                self->m_dismissPrompts
            };
            g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,
                            &SecretServiceDbusMock::emitPromptCompletion,
                            completion, nullptr);
            return;
        }

        if (g_str_equal(interfaceName, PromptInterface)
            && g_str_equal(methodName, "Dismiss")) {
            g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));
            return;
        }

        if (g_str_equal(interfaceName, CollectionInterface)
            && g_str_equal(methodName, "SearchItems")) {
            const bool isDefaultCollection =
                g_str_equal(objectPath, DefaultCollectionPath);
            const bool isPrivateCollection =
                g_str_equal(objectPath, PrivateCollectionPath);
            if (isDefaultCollection)
                ++self->m_defaultCollectionSearchCalls;
            else if (isPrivateCollection)
                ++self->m_privateCollectionSearchCalls;

            GVariantBuilder results;
            g_variant_builder_init(&results, G_VARIANT_TYPE("ao"));
            if (isDefaultCollection) {
                g_variant_builder_add(&results, "o", self->m_itemPath.constData());
                if (self->m_lockSecondItemDuringFirstDelete)
                    g_variant_builder_add(&results, "o", self->m_secondItemPath.constData());
            } else if (isPrivateCollection && self->m_placeItemInPrivateCollection) {
                g_variant_builder_add(&results, "o", self->m_secondItemPath.constData());
            }
            g_dbus_method_invocation_return_value(
                invocation, g_variant_new("(@ao)", g_variant_builder_end(&results)));
            return;
        }

        if (g_str_equal(interfaceName, CollectionInterface)
            && g_str_equal(methodName, "CreateItem")) {
            ++self->m_createItemCalls;
            self->m_lastCreateItemCollectionPath = QByteArray(objectPath);
            const char *createdItemPath = g_str_equal(objectPath, PrivateCollectionPath)
                                              ? self->m_secondItemPath.constData()
                                              : self->m_itemPath.constData();
            g_dbus_method_invocation_return_value(
                invocation, g_variant_new("(oo)", createdItemPath, "/"));
            return;
        }

        if (g_str_equal(interfaceName, ItemInterface)
            && g_str_equal(methodName, "Delete")) {
            ++self->m_deleteCalls;
            self->m_lastDeletedItemPath = QByteArray(objectPath);
            if (self->m_lockSecondItemDuringFirstDelete && self->m_deleteCalls == 1) {
                // Secret Service does not guarantee search-result ordering.
                // Re-lock whichever matching item was not selected by the
                // first Delete call, regardless of which path libsecret visits first.
                const char *lockedItemPath =
                    g_str_equal(objectPath, self->m_itemPath.constData())
                        ? self->m_secondItemPath.constData()
                        : self->m_itemPath.constData();
                self->m_lockedItemPath = QByteArray(lockedItemPath);

                GVariantBuilder changedProperties;
                GVariantBuilder invalidatedProperties;
                g_variant_builder_init(&changedProperties, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&changedProperties, "{sv}", "Locked",
                                      g_variant_new_boolean(TRUE));
                g_variant_builder_init(&invalidatedProperties, G_VARIANT_TYPE("as"));
                GError *signalError = nullptr;
                const gboolean emitted = g_dbus_connection_emit_signal(
                    connection,
                    nullptr,
                    lockedItemPath,
                    "org.freedesktop.DBus.Properties",
                    "PropertiesChanged",
                    g_variant_new("(s@a{sv}@as)",
                                  ItemInterface,
                                  g_variant_builder_end(&changedProperties),
                                  g_variant_builder_end(&invalidatedProperties)),
                    &signalError);
                if (!emitted) {
                    g_dbus_method_invocation_return_gerror(invocation, signalError);
                    g_clear_error(&signalError);
                    return;
                }

                // Ensure the transition signal reaches the bus before the Delete
                // reply. Defer that reply so the test's main context can dispatch
                // PropertiesChanged and update libsecret's cached Locked property.
                if (!g_dbus_connection_flush_sync(connection, nullptr, &signalError)) {
                    if (signalError) {
                        g_dbus_method_invocation_return_gerror(invocation, signalError);
                        g_clear_error(&signalError);
                    } else {
                        g_dbus_method_invocation_return_error(
                            invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                            "Could not flush the mock lock transition");
                    }
                    return;
                }

                g_timeout_add(50, &SecretServiceDbusMock::completeDeferredDelete,
                             g_object_ref(invocation));
                return;
            }
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(o)", "/"));
            return;
        }

        g_dbus_method_invocation_return_error(
            invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
            "Unexpected mock Secret Service method: %s.%s", interfaceName, methodName);
    }

    static GVariant *getProperty(GDBusConnection *,
                                 const gchar *,
                                 const gchar *objectPath,
                                 const gchar *interfaceName,
                                 const gchar *propertyName,
                                 GError **error,
                                 gpointer userData)
    {
        auto *self = static_cast<SecretServiceDbusMock *>(userData);

        if (g_str_equal(interfaceName, ServiceInterface)
            && g_str_equal(propertyName, "Collections")) {
            GVariantBuilder collections;
            g_variant_builder_init(&collections, G_VARIANT_TYPE("ao"));
            g_variant_builder_add(&collections, "o", DefaultCollectionPath);
            g_variant_builder_add(&collections, "o", PrivateCollectionPath);
            return g_variant_builder_end(&collections);
        }

        if (g_str_equal(interfaceName, CollectionInterface)) {
            if (g_str_equal(propertyName, "Items")) {
                if (g_str_equal(objectPath, DefaultCollectionPath))
                    ++self->m_defaultCollectionItemsReads;
                else if (g_str_equal(objectPath, PrivateCollectionPath))
                    ++self->m_privateCollectionItemsReads;

                GVariantBuilder items;
                g_variant_builder_init(&items, G_VARIANT_TYPE("ao"));
                if (g_str_equal(objectPath, DefaultCollectionPath)) {
                    g_variant_builder_add(&items, "o", self->m_itemPath.constData());
                    if (self->m_lockSecondItemDuringFirstDelete)
                        g_variant_builder_add(&items, "o", self->m_secondItemPath.constData());
                } else if (self->m_placeItemInPrivateCollection
                           && !self->m_privateCollectionLocked) {
                    g_variant_builder_add(&items, "o", self->m_secondItemPath.constData());
                }
                return g_variant_builder_end(&items);
            }
            if (g_str_equal(propertyName, "Label")) {
                return g_variant_new_string(
                    g_str_equal(objectPath, DefaultCollectionPath)
                        ? "Default keyring"
                        : "Private credential database");
            }
            if (g_str_equal(propertyName, "Locked"))
                return g_variant_new_boolean(
                    g_str_equal(objectPath, PrivateCollectionPath)
                        ? self->m_privateCollectionLocked
                        : FALSE);
            if (g_str_equal(propertyName, "Created")
                || g_str_equal(propertyName, "Modified"))
                return g_variant_new_uint64(1);
        }

        if (g_str_equal(interfaceName, ItemInterface)) {
            if (g_str_equal(propertyName, "Attributes")) {
                GVariantBuilder attributes;
                g_variant_builder_init(&attributes, G_VARIANT_TYPE("a{ss}"));
                g_variant_builder_add(&attributes, "{ss}", "identifier",
                                      self->m_identifier.constData());
                return g_variant_builder_end(&attributes);
            }
            if (g_str_equal(propertyName, "Label"))
                return g_variant_new_string("Asteria D-Bus integration fixture");
            if (g_str_equal(propertyName, "Locked")) {
                if (self->m_lockItemDuringGetSecret || self->m_provideUnlockedSecret)
                    return g_variant_new_boolean(self->m_itemLockedDuringGetSecret);
                if (!self->m_lockSecondItemDuringFirstDelete)
                    return g_variant_new_boolean(TRUE);
                return g_variant_new_boolean(
                    !self->m_lockedItemPath.isEmpty()
                    && self->m_lockedItemPath == QByteArray(objectPath));
            }
            if (g_str_equal(propertyName, "Created")
                || g_str_equal(propertyName, "Modified"))
                return g_variant_new_uint64(1);
        }

        g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY,
                    "Unexpected mock Secret Service property: %s.%s",
                    interfaceName, propertyName);
        return nullptr;
    }

    GDBusConnection *m_connection = nullptr;
    GDBusNodeInfo *m_nodeInfo = nullptr;
    guint m_serviceRegistration = 0;
    guint m_sessionRegistration = 0;
    guint m_itemRegistration = 0;
    guint m_secondItemRegistration = 0;
    guint m_promptRegistration = 0;
    guint m_defaultCollectionRegistration = 0;
    guint m_privateCollectionRegistration = 0;
    QByteArray m_identifier = QByteArray(SecretIdentifier);
    QString m_startError;
    bool m_dropOwnerOnAliasResolution = false;
    bool m_lockSecondItemDuringFirstDelete = false;
    bool m_lockItemDuringGetSecret = false;
    bool m_provideUnlockedSecret = false;
    bool m_placeItemInPrivateCollection = false;
    bool m_privateCollectionLocked = true;
    bool m_dismissPrompts = true;
    bool m_itemLockedDuringGetSecret = false;
    QByteArray m_lockedItemPath;
    QByteArray m_itemPath = QByteArray(ItemPath);
    QByteArray m_secondItemPath = QByteArray(SecondItemPath);
    std::vector<guint> m_additionalItemRegistrations;
    int m_scenarioNumber = 0;
    int m_defaultCollectionItemsReads = 0;
    int m_privateCollectionItemsReads = 0;
    int m_defaultCollectionSearchCalls = 0;
    int m_privateCollectionSearchCalls = 0;
    int m_unlockCalls = 0;
    int m_promptCalls = 0;
    int m_deleteCalls = 0;
    int m_openSessionCalls = 0;
    int m_unsupportedSessionRequests = 0;
    int m_plainSessionRequests = 0;
    int m_getSecretsCalls = 0;
    int m_getSecretCalls = 0;
    int m_createItemCalls = 0;
    QByteArray m_lastGetSecretItemPath;
    QByteArray m_lastDeletedItemPath;
    QByteArray m_lastCreateItemCollectionPath;
};

} // namespace

class tst_SecretServiceDbus final : public QObject
{
    Q_OBJECT

private:
    GTestDBus *m_bus = nullptr;
    std::unique_ptr<SecretServiceDbusMock> m_service;

private Q_SLOTS:
    void initTestCase()
    {
        m_bus = g_test_dbus_new(G_TEST_DBUS_NONE);
        QVERIFY(m_bus);
        g_test_dbus_up(m_bus);
        const char *address = g_test_dbus_get_bus_address(m_bus);
        QVERIFY(address);

        // libsecret/GIO share a process-wide session-bus connection. Keep its
        // mock service owner stable between test cases and reset only the
        // scenario state, rather than closing/re-registering the service.
        m_service = std::make_unique<SecretServiceDbusMock>(address);
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));
    }

    void cleanupTestCase()
    {
        g_message("Secret Service D-Bus test cleanup: begin");
        g_message("Secret Service D-Bus test cleanup: releasing mock service");
        m_service.reset();
        g_message("Secret Service D-Bus test cleanup: mock service released");
        if (m_bus) {
            g_message("Secret Service D-Bus test cleanup: stopping test bus");
            g_test_dbus_down(m_bus);
            g_message("Secret Service D-Bus test cleanup: test bus stopped");
            g_object_unref(m_bus);
            m_bus = nullptr;
        }
        g_message("Secret Service D-Bus test cleanup: complete");
    }

    void cancelledUnlockPromptKeepsLookupAndRemovalFailClosed()
    {
        m_service->reset();
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        SecretServiceStore store;
        const QString identifier = QString::fromLatin1(SecretIdentifier);
        QString error;
        QByteArray recovered("stale output must be cleared");
        bool readSucceeded = true;

        runWorkerWhileDispatchingDbus([&] {
            readSucceeded = store.secret(identifier, {}, &recovered, &error);
        });

        QVERIFY(!readSucceeded);
        QVERIFY(recovered.isEmpty());
        QVERIFY(error.contains(QStringLiteral("still locked")));

        error.clear();
        bool removeSucceeded = true;
        runWorkerWhileDispatchingDbus([&] {
            removeSucceeded = store.removeSecret(identifier, {}, &error);
        });

        QVERIFY(!removeSucceeded);
        QVERIFY(error.contains(QStringLiteral("still locked")));
        QCOMPARE(m_service->unlockCalls(), 2);
        QCOMPARE(m_service->promptCalls(), 2);
        QCOMPARE(m_service->deleteCalls(), 0);
    }

    void lockTransitionDuringRemovalStopsBeforeDeletingTheNewlyLockedItem()
    {
        m_service->reset(false, true);
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        SecretServiceStore store;
        const QString identifier = QString::fromLatin1(SecretIdentifier);
        QString error;
        bool removeSucceeded = true;

        runWorkerWhileDispatchingDbus([&] {
            removeSucceeded = store.removeSecret(identifier, {}, &error);
        });

        QVERIFY(!removeSucceeded);
        QVERIFY(!error.isEmpty());
        // The collection search asks libsecret to unlock matching items once.
        // After the first Delete, the second item's relock is observed by
        // Asteria's pre-delete check, so no second unlock or Delete is issued.
        QCOMPARE(m_service->unlockCalls(), 1);
        QCOMPARE(m_service->promptCalls(), 0);
        QCOMPARE(m_service->deleteCalls(), 1);
    }

    void listsSecretServiceCollectionsWithLabelsAndLockState()
    {
        m_service->reset();
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        QString error;
        QList<SecretServiceCollectionInfo> collections;
        runWorkerWhileDispatchingDbus([&] {
            collections = SecretServiceStore::availableCollections(&error);
        });

        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(collections.size(), 2);

        QMap<QString, SecretServiceCollectionInfo> byPath;
        for (const auto &collection : collections)
            byPath.insert(collection.objectPath, collection);

        QVERIFY(byPath.contains(QString::fromLatin1(DefaultCollectionPath)));
        QVERIFY(byPath.contains(QString::fromLatin1(PrivateCollectionPath)));
        QCOMPARE(byPath.value(QString::fromLatin1(DefaultCollectionPath)).label,
                 QStringLiteral("Default keyring"));
        QVERIFY(!byPath.value(QString::fromLatin1(DefaultCollectionPath)).locked);
        QCOMPARE(byPath.value(QString::fromLatin1(PrivateCollectionPath)).label,
                 QStringLiteral("Private credential database"));
        QVERIFY(byPath.value(QString::fromLatin1(PrivateCollectionPath)).locked);
    }

    void unlockedSecretRetrievalReturnsDecodedSecret()
    {
        m_service->reset(false, false, false, true);
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        SecretServiceStore store;
        const QString identifier = QString::fromLatin1(SecretIdentifier);
        QString error;
        QByteArray recovered("stale output must be cleared");
        bool readSucceeded = false;

        runWorkerWhileDispatchingDbus([&] {
            readSucceeded = store.secret(identifier, {}, &recovered, &error);
        });

        QVERIFY2(readSucceeded, qPrintable(error));
        QVERIFY(error.isEmpty());
        QCOMPARE(recovered, QByteArray("secret"));
        QCOMPARE(m_service->getSecretCalls(), 1);
        QCOMPARE(m_service->getSecretsCalls(), 0);
        QCOMPARE(m_service->unsupportedSessionRequests(), 1);
        QCOMPARE(m_service->plainSessionRequests(), 1);
        QCOMPARE(m_service->deleteCalls(), 0);
    }

    void lockTransitionDuringSecretRetrievalClearsOutput()
    {
        m_service->reset(false, false, true);
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        SecretServiceStore store;
        const QString identifier = QString::fromLatin1(SecretIdentifier);
        QString error;
        QByteArray recovered("stale output must be cleared");
        bool readSucceeded = true;

        runWorkerWhileDispatchingDbus([&] {
            readSucceeded = store.secret(identifier, {}, &recovered, &error);
        });

        QVERIFY(!readSucceeded);
        QVERIFY(recovered.isEmpty());
        QVERIFY(error.contains(QStringLiteral("still locked")));
        QCOMPARE(m_service->getSecretCalls(), 1);
        QCOMPARE(m_service->getSecretsCalls(), 0);
        QCOMPARE(m_service->deleteCalls(), 0);
    }

    void selectedCollectionRetrievesOnlyItsOwnSecret()
    {
        m_service->reset(false, false, false, true, true, false);
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        SecretServiceStore store(QString::fromLatin1(PrivateCollectionPath));
        const QString identifier = QString::fromLatin1(SecretIdentifier);
        QString error;
        QByteArray recovered;
        bool readSucceeded = false;

        runWorkerWhileDispatchingDbus([&] {
            readSucceeded = store.secret(identifier, {}, &recovered, &error);
        });

        QVERIFY2(readSucceeded, qPrintable(error));
        QCOMPARE(recovered, QByteArray("private secret"));
        QCOMPARE(m_service->lastGetSecretItemPath(), m_service->secondItemPathForTest());
        QVERIFY(m_service->privateCollectionItemsReads() > 0);
        QCOMPARE(m_service->privateCollectionSearchCalls(), 1);
        QCOMPARE(m_service->defaultCollectionSearchCalls(), 0);
        QCOMPARE(m_service->defaultCollectionItemsReads(), 0);
    }

    void selectedCollectionRemovesOnlyItsOwnSecret()
    {
        m_service->reset(false, false, false, true, true, false);
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        SecretServiceStore store(QString::fromLatin1(PrivateCollectionPath));
        const QString identifier = QString::fromLatin1(SecretIdentifier);
        QString error;
        bool removeSucceeded = false;

        runWorkerWhileDispatchingDbus([&] {
            removeSucceeded = store.removeSecret(identifier, {}, &error);
        });

        QVERIFY2(removeSucceeded, qPrintable(error));
        QCOMPARE(m_service->deleteCalls(), 1);
        QCOMPARE(m_service->lastDeletedItemPath(), m_service->secondItemPathForTest());
        QVERIFY(m_service->privateCollectionItemsReads() > 0);
        QCOMPARE(m_service->privateCollectionSearchCalls(), 1);
        QCOMPARE(m_service->defaultCollectionSearchCalls(), 0);
        QCOMPARE(m_service->defaultCollectionItemsReads(), 0);
    }

    void unavailableSelectedCollectionDoesNotFallBackToDefault()
    {
        m_service->reset(false, false, false, true, true, false);
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        SecretServiceStore store(
            QStringLiteral("/org/freedesktop/secrets/collection/missing"));
        const QString identifier = QString::fromLatin1(SecretIdentifier);
        QString error;
        QByteArray recovered("stale output must be cleared");
        bool readSucceeded = true;

        runWorkerWhileDispatchingDbus([&] {
            readSucceeded = store.secret(identifier, {}, &recovered, &error);
        });

        QVERIFY(!readSucceeded);
        QVERIFY(recovered.isEmpty());
        QVERIFY(!error.isEmpty());
        QCOMPARE(m_service->defaultCollectionItemsReads(), 0);
        QCOMPARE(m_service->privateCollectionItemsReads(), 0);
        QCOMPARE(m_service->getSecretCalls(), 0);
    }

    void selectedLockedCollectionPromptDismissalFailsClosed()
    {
        m_service->reset(false, false, false, true, true, true);
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        SecretServiceStore store(QString::fromLatin1(PrivateCollectionPath));
        const QString identifier = QString::fromLatin1(SecretIdentifier);
        QString error;
        QByteArray recovered("stale output must be cleared");
        bool readSucceeded = true;

        runWorkerWhileDispatchingDbus([&] {
            readSucceeded = store.secret(identifier, {}, &recovered, &error);
        });

        QVERIFY(!readSucceeded);
        QVERIFY(recovered.isEmpty());
        QVERIFY(error.contains(QStringLiteral("remains locked")));
        QCOMPARE(m_service->unlockCalls(), 1);
        QCOMPARE(m_service->promptCalls(), 1);
        QCOMPARE(m_service->getSecretCalls(), 0);
        // The initial proxy property cache includes the locked collection's
        // empty Items list. A dismissed prompt must not start a collection search.
        QCOMPARE(m_service->privateCollectionItemsReads(), 1);
        QCOMPARE(m_service->privateCollectionSearchCalls(), 0);
        QCOMPARE(m_service->defaultCollectionItemsReads(), 0);
    }

    void selectedLockedCollectionAcceptanceReloadsItems()
    {
        m_service->reset(false, false, false, true, true, true, false);
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        SecretServiceStore store(QString::fromLatin1(PrivateCollectionPath));
        const QString identifier = QString::fromLatin1(SecretIdentifier);
        QString error;
        QByteArray recovered;
        bool readSucceeded = false;

        runWorkerWhileDispatchingDbus([&] {
            readSucceeded = store.secret(identifier, {}, &recovered, &error);
        });

        QVERIFY2(readSucceeded, qPrintable(error));
        QCOMPARE(recovered, QByteArray("private secret"));
        // One Unlock is for the initially locked collection; the other is
        // libsecret's normal per-item unlock during collection search.
        QCOMPARE(m_service->unlockCalls(), 2);
        QCOMPARE(m_service->promptCalls(), 1);
        QCOMPARE(m_service->privateCollectionItemsReads(), 2);
        QCOMPARE(m_service->privateCollectionSearchCalls(), 1);
        QCOMPARE(m_service->defaultCollectionItemsReads(), 0);
        QCOMPARE(m_service->defaultCollectionSearchCalls(), 0);
        QCOMPARE(m_service->lastGetSecretItemPath(), m_service->secondItemPathForTest());
    }

    void selectedCollectionWritesToItsOwnObjectPath()
    {
        m_service->reset(false, false, false, true, false, false);
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        SecretServiceStore store(QString::fromLatin1(PrivateCollectionPath));
        const QString identifier = QString::fromLatin1(SecretIdentifier);
        const QByteArray password("private collection password");
        QString error;
        bool writeSucceeded = false;

        runWorkerWhileDispatchingDbus([&] {
            writeSucceeded = store.setSecret(
                identifier, QByteArrayView(password), {}, &error);
        });

        QVERIFY2(writeSucceeded, qPrintable(error));
        QCOMPARE(m_service->createItemCalls(), 1);
        QCOMPARE(m_service->lastCreateItemCollectionPath(),
                 QByteArray(PrivateCollectionPath));
    }

    void serviceOwnerLossDuringCollectionResolutionIsAProviderError()
    {
        // Keep this last: resolving the default alias intentionally drops the provider owner.
        m_service->reset(true);
        QVERIFY2(m_service->isReady(), qPrintable(m_service->startError()));

        SecretServiceStore store;
        const QString identifier = QString::fromLatin1(SecretIdentifier);
        QString error;
        QByteArray recovered("stale output must be cleared");
        bool readSucceeded = true;

        runWorkerWhileDispatchingDbus([&] {
            readSucceeded = store.secret(identifier, {}, &recovered, &error);
        });

        QVERIFY(!readSucceeded);
        QVERIFY(recovered.isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(error != QStringLiteral("The secret was not found in the system keyring"));

        error.clear();
        bool removeSucceeded = true;
        runWorkerWhileDispatchingDbus([&] {
            removeSucceeded = store.removeSecret(identifier, {}, &error);
        });

        QVERIFY(!removeSucceeded);
        QVERIFY(!error.isEmpty());
        QVERIFY(error != QStringLiteral("The secret was not found in the system keyring"));
        QCOMPARE(m_service->deleteCalls(), 0);
    }
};

QTEST_GUILESS_MAIN(tst_SecretServiceDbus)
#include "tst_secretservicedbus.moc"
