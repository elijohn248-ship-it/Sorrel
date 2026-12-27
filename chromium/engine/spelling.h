// Spell check with the US English dictionary Aureo ships (chromium/deps.json ▸
// spelling). Chromium reads its dictionaries from <user data>/Dictionaries and
// downloads a missing one from Google: Aureo puts its own copy there before
// Chromium starts, and keeps spell check off when it can't (spec S8).
#ifndef BIRCH_ENGINE_SPELLING_H_
#define BIRCH_ENGINE_SPELLING_H_

#include <string>

namespace birch::engine {

// Before CefInitialize. |root|: Chromium's user data folder in the profile.
void InstallSpellingDictionary(const std::string& root);
// The dictionary is in place, so checking may be turned on.
bool SpellingReady();

}  // namespace birch::engine

#endif  // BIRCH_ENGINE_SPELLING_H_
