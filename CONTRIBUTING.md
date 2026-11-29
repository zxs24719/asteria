# Contributing

Asteria is intended to be free software and welcomes code, documentation, accessibility and translation contributions.

Before submitting a patch:

- Keep protocol work tied to a specific RFC/XEP revision.
- Do not silently weaken TLS validation or downgrade authentication.
- Do not call a feature complete merely because a QXmpp manager exists; add UI, persistence, errors and interoperability tests.
- Never log passwords, OMEMO keys, authentication tokens or message bodies by default.
- Keep translation strings in `qsTr()` and update the Qt Linguist catalogues.
- Test with at least one real XMPP server and record the server/version and relevant advertised features.

For security reports, follow the responsible disclosure process documented by the relevant upstream dependency and do not publish exploit details before maintainers can respond.
