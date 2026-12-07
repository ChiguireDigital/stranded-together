// Round 47 (M13 G106 / G107; docs/coop-session.md "Catcher fights after a capture", "Round 47"): the one-sided catcher puppet. The
// guest (host_save=1, catcher_link=1, catcher_puppet=1) sees the host's catcher her world lacks as the catcher's own cutscene body
// (btrules::catlink::TypeOf: demo_ctq_main_def for the Quad, demo_cto_main_knot for the Octopus, demo_ctt_main_def_new for the Titan;
// DSControlledEntityResource: no AI, no attack, no grab, nothing that can hurt her or write anything), its collision off, placed at
// his catcher's place from CATCH (bt_catcher's view, 4 Hz) and turned to face her Sam, in its neutral pose (no pose stream: a catcher
// is not the 77-joint skeleton). The pick is btrules::catlink::PickPuppets (his live catcher of a type in catcher_link_types with a
// body, not paired, none of hers of its class within 60 m, her Sam within 300 m (350 m once up), one body per 10 m cluster, two at
// most), held 2 s before the body loads. A body leaves when his catcher leaves the pick for 1.5 s, on the link's loss, the partner
// gone or the link off; a load forgets it without game calls and tears the orphan down after the load. Her hits on the body are not
// measured (it has no damage component): her test hits (catcher_link 2) still reach his catcher. No custom UI: log lines only.
// Every line starts "[bt] catpuppet:". Driven by bt_catlink's guest pass (2 Hz, the game thread).
#pragma once

#include <cstddef>
#include <cstdint>

#include "bt_catlink_rules.hpp"
#include "bt_feature.hpp"

namespace st::bt::catpuppet {

// Bootstrap thread (bt_catlink's Install): on only for a host_save=1 guest with the link on and catcher_puppet=1.
void Install(const Config& config, bool link_on) noexcept;
// Game thread, the guest's catcher-link pass (2 Hz, not while loading): the host's catchers in her view, her own records, the
// pairs, her Sam, and whether the two games are in the same area (round 47 F0: btrules::catlink::AreaMatchOf; another or an unknown
// area: no body picked and every body up removed, as his places are not her map's). Polls the loads, picks, places, shows and
// removes the bodies.
void Pass(double now_ms, const btrules::catlink::Cat* host, int nh, const btrules::catlink::Cat* her, int ng, const btrules::catlink::Pair* p, int np,
          const double* me, bool me_ok, btrules::catlink::AreaMatch area) noexcept;
// Game thread: every body hidden and torn down now (link lost, partner gone, the host no longer takes the link).
void Clear(const char* why) noexcept;
// Game thread: a load began: every body is forgotten without a game call (kept as an orphan, torn down at the first pass after it).
void OnLoadStart() noexcept;
void EmergencyStop() noexcept;  // any thread: nothing more is loaded, placed or shown
bool Shows(std::uint32_t host_key) noexcept;  // game thread: a body stands for his catcher `host_key` now
bool On() noexcept;
void Status(char* out, std::size_t cap) noexcept;  // one line (no "[bt]" prefix)

}  // namespace st::bt::catpuppet
