# GitHub issue reporting guide

The repository provides four GitHub Issue Forms under .github/ISSUE_TEMPLATE:

- **Bug report** captures the affected component, Asteria commit, OS/Qt/QXmpp versions, reproducibility, exact steps, expected and actual results, relevant logs and a testable fix condition.
- **Feature request** starts with the user problem and asks for the intended workflow, acceptance criteria, compatibility, privacy/security considerations and alternatives.
- **XMPP interoperability report** records the exact RFC/XEP profile, Asteria/server/peer versions, service-discovery evidence, reproduction state and a minimal redacted stanza exchange.
- **Build or platform support** records the target OS/architecture, compiler, Qt kit, QXmpp provenance, CMake generator, exact commands and first useful build error.

## What makes an issue actionable

A maintainer or coding agent should be able to use the report as a debugging starting point:

1. Identify the relevant subsystem, protocol/profile and commit.
2. Inspect the corresponding implementation, tests and Roadmap entry.
3. Reproduce the behaviour or create a focused failing test.
4. Make the smallest change that satisfies the reported acceptance criteria without weakening security or privacy.
5. Run focused Qt Test targets and the GNU/Linux CI workflow, then update feature/roadmap documentation if behaviour changes.

For bugs, prefer numbered reproduction steps and concise error excerpts. For protocol defects, preserve XML element names, namespaces, relevant attributes and stanza ordering while replacing private values with stable placeholders. For build reports, include the exact configure/build commands and the first meaningful error rather than an enormous log dump.

Issue Forms are prompts for useful evidence, not a guarantee that every issue can be solved without further information. A maintainer may still need to ask for a missing version, a minimal reproducer or a safe test environment.

## Sensitive information

Never post passwords, authentication tokens, private keys, recovery codes, private message bodies, personal data or production account credentials. Redact JIDs, IP addresses, hostnames, room names and filesystem paths when they identify a person or private deployment. Do not post exploit details or secret material in a public issue; use a private disclosure channel where available.
