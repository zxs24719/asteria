# Translation workflow

Asteria uses Qt Linguist TS catalogues. British English (en_GB) is the source language. The Simplified Chinese catalogue is a reviewed sample, but it is not yet a complete translation.

## Add or update a language

1. Copy translations/asteria_zh_CN.ts to translations/asteria_<locale>.ts and set the TS language attribute to the matching BCP 47 / Qt locale identifier.
2. Extract current strings from QML and C++ using Qt Linguist's lupdate tool:

   ~~~sh
   lupdate CMakeLists.txt src qml -ts translations/asteria_<locale>.ts
   ~~~

3. Open the TS file in Qt Linguist (linguist) and translate every source string. Keep placeholders such as %1 unchanged and preserve markup / punctuation where needed.
4. Build the project. CMake automatically discovers translations/asteria_*.ts and embeds the generated QM catalogues under the i18n resource prefix.
5. Test the application with that locale and check layouts that need right-to-left direction, input methods, plural forms, date/time formats and text expansion.
6. Submit the TS file with a note about the locale and review status.

## Translation quality

- A locale appearing in the language picker does not imply that a translation exists.
- Do not submit raw machine-translated catalogues as reviewed translations. Machine suggestions must be checked by a fluent human reviewer.
- Preserve technical terms such as XMPP, JID, TLS, OMEMO and XEP where translating them would be confusing.
- Avoid hard-coded assumptions about text width, writing direction or word order.
- Use the exact language/region code from Qt / BCP 47 conventions, and do not reuse one regional catalogue for another region unless the differences have been reviewed.

## Coverage

Only catalogues that exist and contain reviewed translations count as supported translations. The locale picker is currently broader than the completed translation set; untranslated catalogues fall back to English. The project does not claim 200 completed translations yet.
