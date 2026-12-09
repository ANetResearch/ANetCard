// A new friend: both avatars meet, an ANet link joins them and computed
// confetti bursts from each; the light chain runs a rainbow and the motor a
// short roll. Shown after an NFC tap or in-person pairing adds a contact.
#pragma once

#include "avatar.h"
#include "ui.h"

namespace celebrate {

// UI task only. `peer_avatar` null: the plain smiley.
void Show(const char* name, const char* card, const avatar::Code* peer_avatar, const avatar::Code& mine,
          const char* peer_aid);
bool IsCelebratePage(const ui::Page* page);
// What A does on the page ("发消息"): opens the conversation with the peer.
void SetOpenConversation(void (*open)(const char* aid));

}  // namespace celebrate
