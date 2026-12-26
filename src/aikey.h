#pragma once

#include <QString>

// calc's OpenRouter key in the desktop keyring (libsecret), with the
// attributes app=calc key=openrouter, so
//   secret-tool store --label='Calc OpenRouter key' app calc key openrouter
// and calc's own settings field put it in the same place, and
//   secret-tool clear app calc key openrouter
// removes it. The key is never written to a file or shown.
namespace AiKey {

// Empty when there is none or the keyring cannot be reached. Waits as long
// as the keyring takes, also until the user has unlocked it: never called in
// the window's thread. Any thread may call it.
QString load();
// Stores the key; an empty key removes it. False when the keyring refused.
bool store(const QString &key);

} // namespace AiKey
