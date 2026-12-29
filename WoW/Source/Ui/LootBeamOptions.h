#ifndef WOW_SOURCE_UI_LOOTBEAMOPTIONS_H
#define WOW_SOURCE_UI_LOOTBEAMOPTIONS_H

// Adds a localized Loot & Gather Beams category to the game's Video Options frame so every
// LootBeam* / GatherBeam* CVar can be toggled and tuned with checkboxes and sliders.
//
// Call once from CGGameUI::InitializeFrameXML, after FrameXML_CreateFrames and before LoadAddOns.
void LootBeamOptionsRegister();

#endif
