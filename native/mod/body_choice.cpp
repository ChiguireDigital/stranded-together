#include "body_choice.hpp"

#include <cstring>

namespace st::bodies {

OwnChoice ChooseOwn(const char* my_character) {
    OwnChoice c;
    const bool set = my_character && *my_character;
    const Body* asked = set ? FindByKey(my_character) : nullptr;
    c.unknown_key = set && !asked;
    // No role test: the host-only systems (host save, CUTPLAN, the pull, the New Game
    // co-start) follow the role, never the body, so a Fragile host changes none of them.
    c.body = asked ? asked : &Default();
    return c;
}

const char* CharacterWord(const char* key) {
    const Body* b = key && *key ? FindByKey(key) : nullptr;
    if (!b) return "Sam";
    const char* k = b->key;
    // sam and its variants (sam_mule), fragile and fragile_suit: the table keys are lower case
    if (std::strncmp(k, "sam", 3) == 0 && (!k[3] || k[3] == '_')) return "Sam";
    if (std::strncmp(k, "fragile", 7) == 0 && (!k[7] || k[7] == '_')) return "Fragile";
    return b->label;
}

PartnerChoice ChoosePartner(const char* override_key, bool peer_known, std::uint8_t peer_body_id) {
    PartnerChoice c;
    if (override_key && *override_key) {
        if (const Body* b = FindByKey(override_key)) {
            c.body = b;
            c.from_override = true;
            return c;
        }
        c.unknown_override = true;
    }
    if (peer_known && IsOffered(peer_body_id)) {
        c.body = FindById(peer_body_id);
        return c;
    }
    c.peer_not_offered = peer_known;
    c.body = &Default();
    return c;
}

bool StableId::Push(std::uint8_t id) {
    if (!known_) {
        known_ = true;
        shown_ = id;
        count_ = 0;
        return true;
    }
    if (id == shown_) {
        count_ = 0;  // back to the shown id: a short excursion never adds up
        return false;
    }
    if (id != candidate_) {
        candidate_ = id;
        count_ = 0;
    }
    if (++count_ < frames_) return false;
    shown_ = id;
    count_ = 0;
    return true;
}

}  // namespace st::bodies
