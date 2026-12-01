# Contributing

Asteria is intended to be free software and welcomes code, documentation, accessibility and translation contributions.

## Reporting work

Use the repository's GitHub Issue Forms rather than opening an unstructured issue:

- **Bug report:** a reproducible defect, expected/actual behaviour, environment and relevant logs.
- **Feature request:** the user problem, proposed workflow and testable acceptance criteria.
- **Protocol interoperability:** the XEP/profile, server and peer-client versions, service-discovery evidence and a minimal redacted stanza exchange.
- **Build/platform report:** operating system, architecture, Qt/QXmpp toolchain, exact configure/build commands and the first relevant error.

The forms are deliberately structured so a maintainer or coding agent can start from the report, inspect the implicated code and tests, reproduce the failure and verify a patch. Include the Asteria version or Git commit and keep reproduction steps minimal. See [Issue reporting guide](docs/ISSUE-TEMPLATES.md).

**Never attach passwords, authentication tokens, private keys, recovery codes, unredacted private chat text or full account credentials.** Redact JIDs, IP addresses, hostnames, filesystem paths and message content where they identify people or infrastructure. Keep enough protocol structure and error text to make the report useful.

## Before submitting a patch

- Keep protocol work tied to a specific RFC/XEP revision.
- Do not silently weaken TLS validation or downgrade authentication.
- Do not call a feature complete merely because a QXmpp manager exists; add UI, persistence, errors and interoperability tests.
- Never log passwords, OMEMO keys, authentication tokens or message bodies by default.
- Keep translation strings in qsTr() and update the Qt Linguist catalogues.
- Test with at least one real XMPP server and record the server/version and relevant advertised features.

For security reports, use a private disclosure channel where available; do not publish exploit details or secret material in a public issue.
