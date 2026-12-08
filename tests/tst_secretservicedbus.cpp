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
    <method name="SearchItems">
      <arg name="attributes" type="a{ss}" direction="in"/>
      <arg name="unlocked" type="ao" direction="out"/>
      <arg name="locked" type="ao" direction="out"/>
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
                                   bool dropOwnerOnSearch = false,
                                   bool lockSecondItemDuringFirstDelete = false,
                                   bool lockItemDuringGetSecrets = false,
                                   bool provideUnlockedSecret = false)
        : m_dropOwnerOnSearch(dropOwnerOnSearch),
          m_lockSecondItemDuringFirstDelete(lockSecondItemDuringFirstDelete),
          m_lockItemDuringGetSecrets(lockItemDuringGetSecrets),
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

            GError *error = nullptr;
            g_dbus_connection_close_sync(m_connection, nullptr, &error);
            g_clear_error(&error);
        }
        if (m_connection)
            g_object_unref(m_connection);
        if (m_nodeInfo)
            g_dbus_node_info_unref(m_nodeInfo);
    }

    bool isReady() const { return m_startError.isEmpty() && m_connection != nullptr; }
    QString startError() const { return m_startError; }
    int searchCalls() const { return m_searchCalls; }
    int unlockCalls() const { return m_unlockCalls; }
    int promptCalls() const { return m_promptCalls; }
    int deleteCalls() const { return m_deleteCalls; }
    int openSessionCalls() const { return m_openSessionCalls; }
    int unsupportedSessionRequests() const { return m_unsupportedSessionRequests; }
    int plainSessionRequests() const { return m_plainSessionRequests; }
    int getSecretsCalls() const { return m_getSecretsCalls; }
    int getSecretCalls() const { return m_getSecretCalls; }

    void reset(bool dropOwnerOnSearch = false,
               bool lockSecondItemDuringFirstDelete = false,
               bool lockItemDuringGetSecrets = false,
               bool provideUnlockedSecret = false)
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

        m_dropOwnerOnSearch = dropOwnerOnSearch;
        m_lockSecondItemDuringFirstDelete = lockSecondItemDuringFirstDelete;
        m_lockItemDuringGetSecrets = lockItemDuringGetSecrets;
        m_provideUnlockedSecret = provideUnlockedSecret;
        m_itemLockedDuringGetSecrets = false;
        m_lockedItemPath.clear();
        m_searchCalls = 0;
        m_unlockCalls = 0;
        m_promptCalls = 0;
        m_deleteCalls = 0;
        m_openSessionCalls = 0;
        m_unsupportedSessionRequests = 0;
        m_plainSessionRequests = 0;
        m_getSecretsCalls = 0;
        m_getSecretCalls = 0;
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

    static gboolean emitCancelledPromptCompletion(gpointer userData)
    {
        auto *connection = G_DBUS_CONNECTION(userData);
        GVariantBuilder resultBuilder;
        g_variant_builder_init(&resultBuilder, G_VARIANT_TYPE("ao"));
        GVariant *result = g_variant_new_variant(g_variant_builder_end(&resultBuilder));
        GError *error = nullptr;
        g_dbus_connection_emit_signal(
            connection,
            nullptr,
            PromptPath,
            PromptInterface,
            "Completed",
            g_variant_new("(b@v)", TRUE, result),
            &error);
        g_clear_error(&error);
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

    static GVariant *secretItemReply(GVariant *parameters)
    {
        const gchar *sessionPath = nullptr;
        g_variant_get(parameters, "(&o)", &sessionPath);

        // Item.GetSecret returns one Secret struct, wrapped in the D-Bus
        // method's single out-argument tuple.
        constexpr char EncodedSecret[] = "c2VjcmV0";
        GVariant *secretParameters = g_variant_new_fixed_array(
            G_VARIANT_TYPE_BYTE, nullptr, 0, sizeof(guint8));
        GVariant *value = g_variant_new_fixed_array(
            G_VARIANT_TYPE_BYTE, EncodedSecret, sizeof(EncodedSecret) - 1, sizeof(guint8));
        GVariant *secret = g_variant_new(
            "(o@ay@ays)", sessionPath, secretParameters, value, "text/plain");
        return g_variant_new("(@(oayays))", secret);
    }

    static gboolean completeDeferredGetSecrets(gpointer userData)
    {
        auto *invocation = G_DBUS_METHOD_INVOCATION(userData);
        g_dbus_method_invocation_return_value(
            invocation, secretReply(g_dbus_method_invocation_get_parameters(invocation)));
        g_object_unref(invocation);
        return G_SOURCE_REMOVE;
    }

    static gboolean completeDeferredGetSecret(gpointer userData)
    {
        auto *invocation = G_DBUS_METHOD_INVOCATION(userData);
        g_dbus_method_invocation_return_value(
            invocation, secretItemReply(g_dbus_method_invocation_get_parameters(invocation)));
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
            if (self->m_lockItemDuringGetSecrets && !self->m_itemLockedDuringGetSecrets) {
                self->m_itemLockedDuringGetSecrets = true;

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

                // Let libsecret's main-context notification handler update the
                // item's cached Locked property before the secret payload arrives.
                g_timeout_add(50, &SecretServiceDbusMock::completeDeferredGetSecrets,
                              g_object_ref(invocation));
                return;
            }
            g_dbus_method_invocation_return_value(invocation, secretReply(methodParameters));
            return;
        }

        if (g_str_equal(interfaceName, ItemInterface)
            && g_str_equal(methodName, "GetSecret")) {
            ++self->m_getSecretCalls;
            g_dbus_method_invocation_return_value(
                invocation, secretItemReply(methodParameters));
            return;
        }

        if (g_str_equal(interfaceName, ServiceInterface)
            && g_str_equal(methodName, "SearchItems")) {
            ++self->m_searchCalls;
            if (self->m_dropOwnerOnSearch) {
                self->m_dropOwnerOnSearch = false;
                // Deliberately do not answer this in-flight call. Closing the
                // service connection makes the well-known name disappear.
                g_dbus_connection_close(connection, nullptr, nullptr, nullptr);
                return;
            }

            GVariantBuilder unlocked;
            GVariantBuilder locked;
            g_variant_builder_init(&unlocked, G_VARIANT_TYPE("ao"));
            g_variant_builder_init(&locked, G_VARIANT_TYPE("ao"));
            if (self->m_lockSecondItemDuringFirstDelete) {
                g_variant_builder_add(&unlocked, "o", self->m_itemPath.constData());
                g_variant_builder_add(&unlocked, "o", self->m_secondItemPath.constData());
            } else if (self->m_lockItemDuringGetSecrets || self->m_provideUnlockedSecret) {
                g_variant_builder_add(&unlocked, "o", self->m_itemPath.constData());
            } else {
                g_variant_builder_add(&locked, "o", self->m_itemPath.constData());
            }
            g_dbus_method_invocation_return_value(
                invocation,
                g_variant_new("(@ao@ao)",
                              g_variant_builder_end(&unlocked),
                              g_variant_builder_end(&locked)));
            return;
        }

        if (g_str_equal(interfaceName, ServiceInterface)
            && g_str_equal(methodName, "Unlock")) {
            ++self->m_unlockCalls;
            GVariantBuilder unlocked;
            g_variant_builder_init(&unlocked, G_VARIANT_TYPE("ao"));
            g_dbus_method_invocation_return_value(
                invocation,
                g_variant_new("(@aoo)", g_variant_builder_end(&unlocked), PromptPath));
            return;
        }

        if (g_str_equal(interfaceName, PromptInterface)
            && g_str_equal(methodName, "Prompt")) {
            ++self->m_promptCalls;
            g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));
            // Complete the prompt after its method reply, matching the
            // asynchronous Prompt/Completed sequence of a real Secret Service.
            g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,
                            &SecretServiceDbusMock::emitCancelledPromptCompletion,
                            g_object_ref(connection),
                            g_object_unref);
            return;
        }

        if (g_str_equal(interfaceName, PromptInterface)
            && g_str_equal(methodName, "Dismiss")) {
            g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));
            return;
        }

        if (g_str_equal(interfaceName, ItemInterface)
            && g_str_equal(methodName, "Delete")) {
            ++self->m_deleteCalls;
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
                GVariantBuilder items;
                g_variant_builder_init(&items, G_VARIANT_TYPE("ao"));
                return g_variant_builder_end(&items);
            }
            if (g_str_equal(propertyName, "Label")) {
                return g_variant_new_string(
                    g_str_equal(objectPath, DefaultCollectionPath)
                        ? "Default keyring"
                        : "Private credential database");
            }
            if (g_str_equal(propertyName, "Locked"))
                return g_variant_new_boolean(g_str_equal(objectPath, PrivateCollectionPath));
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
                if (self->m_lockItemDuringGetSecrets || self->m_provideUnlockedSecret)
                    return g_variant_new_boolean(self->m_itemLockedDuringGetSecrets);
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
    bool m_dropOwnerOnSearch = false;
    bool m_lockSecondItemDuringFirstDelete = false;
    bool m_lockItemDuringGetSecrets = false;
    bool m_provideUnlockedSecret = false;
    bool m_itemLockedDuringGetSecrets = false;
    QByteArray m_lockedItemPath;
    QByteArray m_itemPath = QByteArray(ItemPath);
    QByteArray m_secondItemPath = QByteArray(SecondItemPath);
    std::vector<guint> m_additionalItemRegistrations;
    int m_scenarioNumber = 0;
    int m_searchCalls = 0;
    int m_unlockCalls = 0;
    int m_promptCalls = 0;
    int m_deleteCalls = 0;
    int m_openSessionCalls = 0;
    int m_unsupportedSessionRequests = 0;
    int m_plainSessionRequests = 0;
    int m_getSecretsCalls = 0;
    int m_getSecretCalls = 0;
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
        m_service.reset();
        if (m_bus) {
            g_test_dbus_down(m_bus);
            g_object_unref(m_bus);
            m_bus = nullptr;
        }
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
        QCOMPARE(m_service->searchCalls(), 2);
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
        QCOMPARE(m_service->searchCalls(), 1);
        // libsecret may respond to the PropertiesChanged relock by asking for
        // another unlock. The mock dismisses that prompt; removal must still
        // fail closed without attempting to delete the newly locked item.
        QCOMPARE(m_service->unlockCalls(), 1);
        QCOMPARE(m_service->promptCalls(), 1);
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
        QCOMPARE(m_service->searchCalls(), 1);
        QCOMPARE(m_service->getSecretsCalls(), 1);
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
        QCOMPARE(m_service->searchCalls(), 1);
        QCOMPARE(m_service->getSecretsCalls(), 1);
        QCOMPARE(m_service->deleteCalls(), 0);
    }

    void serviceOwnerLossDuringSearchIsAProviderError()
    {
        // Keep this last: it intentionally drops the suite's service owner.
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
        QCOMPARE(m_service->searchCalls(), 1);
        QCOMPARE(m_service->deleteCalls(), 0);
    }
};

QTEST_GUILESS_MAIN(tst_SecretServiceDbus)
#include "tst_secretservicedbus.moc"
