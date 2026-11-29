# Notification standards and platform boundary

**Reviewed: 2026-11-29**

This note records a standards check for Asteria's notification priority. It is intentionally separate from the implementation roadmap: a platform service is not an XMPP extension merely because an XMPP client uses it.

## XEP-0357: Push Notifications

[XEP-0357](https://xmpp.org/extensions/xep-0357.html) is the relevant general XMPP push-notification specification.

It describes how an XMPP server publishes notification information to a client's XMPP Push Service, which can then forward a notification through an external delivery system. The specification expects the application client to perform the bootstrapping and registration required by its preferred push system.

Current published version: **0.4.1 (2020-02-11)**. Current status: **Deferred**.

The specification itself warns that the document was automatically Deferred after inactivity and that implementing the protocol as described is not recommended for production systems. Exploratory implementations are encouraged to help resume standards work.

Consequences for Asteria:

- XEP-0357 is relevant and belongs in the standards investigation.
- Do not claim production-grade, standards-mature push support solely because an XEP-0357 enable/disable exchange works.
- Before relying on it for production, record server support, deployment behaviour, security properties, failure handling and interoperability results.
- Keep notification payloads privacy-minimal and make notification registration revocable.

## UnifiedPush

UnifiedPush is a separate application-to-distributor protocol/ecosystem. It defines how an application registers with a local distributor and receives messages from it; it is not itself an XMPP XEP.

No XEP specifically defining UnifiedPush integration with XMPP was identified in the XMPP Standards Foundation extension registry during this review.

This is deliberately **not an implementation item in the XMPP Roadmap** at this stage.

## Huawei HarmonyOS Push Kit

Huawei documents Push Kit as a HarmonyOS platform service that provides a cloud-to-device notification channel and system-level persistent connection. Its API, token lifecycle and delivery service are platform-specific.

No XEP specifically defining Huawei Push Kit integration with XMPP was identified in the XMPP Standards Foundation extension registry during this review.

This is deliberately **not an implementation item in the XMPP Roadmap** at this stage.

If a future platform integration is approved, its implementation should be isolated from the portable XMPP core behind an optional adapter and build target. A proprietary SDK must not become a required dependency for GNU/Linux, Windows, macOS or Android builds. This is an architectural constraint, not a current roadmap commitment.

## References

- [XEP-0357: Push Notifications](https://xmpp.org/extensions/xep-0357.html)
- [XMPP Standards Foundation extension registry](https://xmpp.org/extensions/)
- [UnifiedPush developer introduction](https://unifiedpush.org/developers/intro/)
- [UnifiedPush Android distributor specification](https://unifiedpush.org/developers/spec/android/)
- [Huawei Push Kit introduction](https://developer.huawei.com/consumer/cn/doc/harmonyos-Guides/push-kit-introduction/)
- [Huawei Push Kit push-service reference](https://developer.huawei.com/consumer/cn/doc/harmonyos-references/push-pushservice/)
