#ifndef WOW_SOURCE_UI_LOOTBEAM_H
#define WOW_SOURCE_UI_LOOTBEAM_H

// A beam of light that rises into the sky over every lootable NPC corpse, tinted with the quality
// of the rarest item the body is known to hold. Ported from the wxl-loot-beam module: the module
// reads the object list, the unit fields and the open loot through the WarcraftXL SDK, while this
// build is the client, so the same steps run against the client's own structures.
//
// The scan runs once per frame from CGWorldFrame::OnWorldUpdate, the draw once per frame from
// CGWorldFrame::OnWorldRender.

void LootBeamRegisterCVars();

// Tracks lootable corpses, advances the fades and the sparkle motes, and drops the table when the
// player changes map. Called once a frame with the frame's elapsed time in seconds.
void LootBeamUpdate(float elapsedSec);

// Draws the queued beacons into the world, additively. Called once a frame after the world's own
// geometry is down, so the depth buffer is complete.
void LootBeamRender();

#endif
