// The string table of the user interface. English is built in; another language
// is a file of "key=text" lines, assets/aka_settings/lang_<code>.txt, chosen
// with the setting `language` and read at boot. No code changes for it.
#pragma once

// The text for `key` in the loaded language, else the English one, else `key`
// itself. Never NULL for a key that is not NULL; valid for ever.
const char *aka_str(const char *key);
