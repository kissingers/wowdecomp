#include "LootBeamOptions.h"

#include "Engine/Source/FrameScript/FrameScript.h"
#include "WoW/Source/Ui/LootBeamOptionsStrings.inc"

// Built in Lua after FrameXML loads so it plugs directly into Blizzard's Video Options panel
// machinery (Okay / Cancel / Default / tooltips) without modifying MPQ FrameXML files.
static const char* const s_lootBeamOptionsScript = R"LUA(
local PANEL = "LootBeamOptionsPanel"

if not VideoOptionsFrame or not VideoOptionsFramePanelContainer then
    return
end

if _G[PANEL] then
    return
end

local function UIUsesChinese()
    if LOCALE_zhCN or LOCALE_zhTW then
        return true
    end

    local sample = GAMEOPTIONS_MENU or OKAY

    if type(sample) == "string" and sample ~= "" then
        return string.find(sample, "[\228-\233][\128-\191][\128-\191]") ~= nil
    end

    local locale = GetLocale and GetLocale()

    return locale == "zhCN" or locale == "zhTW"
end

local L = (UIUsesChinese() and LOOTBEAM_L_ZH) or LOOTBEAM_L_EN

if not L then
    return
end

local CHECK_BOXES = {
    { suffix = "Enable",       cvar = "LootBeam",             label = "enable",       tip = "tipEnable"       },
    { suffix = "GatherEnable", cvar = "GatherBeam",           label = "gatherEnable", tip = "tipGatherEnable" },
    { suffix = "LootColor",    cvar = "LootBeamLootColor",    label = "lootColor",    tip = "tipLootColor"    },
    { suffix = "ThroughWalls", cvar = "LootBeamThroughWalls", label = "throughWalls", tip = "tipThroughWalls" },
}

local SLIDERS = {
    { suffix = "Height",       cvar = "LootBeamHeight",       label = "height",       tip = "tipHeight",       min = 0.5,  max = 20,  step = 0.1  },
    { suffix = "Width",        cvar = "LootBeamWidth",        label = "width",        tip = "tipWidth",        min = 0.05, max = 2,   step = 0.05 },
    { suffix = "GatherHeight", cvar = "GatherBeamHeight",     label = "gatherHeight", tip = "tipGatherHeight", min = 1,    max = 80,  step = 1    },
    { suffix = "GatherWidth",  cvar = "GatherBeamWidth",      label = "gatherWidth",  tip = "tipGatherWidth",  min = 0.05, max = 3,   step = 0.05 },
    { suffix = "Alpha",        cvar = "LootBeamAlpha",        label = "alpha",        tip = "tipAlpha",        min = 0,    max = 1,   step = 0.05 },
    { suffix = "MaxDistance",  cvar = "LootBeamMaxDistance",  label = "maxDistance",  tip = "tipMaxDistance",  min = 10,   max = 200, step = 5    },
    { suffix = "MinQuality",   cvar = "LootBeamMinQuality",   label = "minQuality",   tip = "tipMinQuality",   min = 0,    max = 8,   step = 1    },
    { suffix = "SparkleCount", cvar = "LootBeamSparkleCount", label = "sparkleCount", tip = "tipSparkleCount", min = 0,    max = 32,  step = 1    },
}

-- Two columns sized to VideoOptionsFramePanelContainer (~413x429).
local LEFT = 16
local RIGHT = 214
local BOX_TOP = -86
local BOX_STEP = 28
local SLIDER_TOP = -168
local SLIDER_STEP = 54

local function SetLabel(control, key)
    local text = _G[control:GetName() .. "Text"]

    if text then
        text:SetText(L[key])
    end
end

local function UpdateQualityName()
    local label = _G[PANEL .. "MinQualityText"]

    if not label then
        return
    end

    local index = (tonumber(GetCVar("LootBeamMinQuality")) or 0) + 1
    label:SetText(L.minQuality .. ": " .. (L.tiers[index] or ""))
end

local function UpdateMaxDistanceLabel()
    local name = PANEL .. "MaxDistance"
    local slider = _G[name]
    local label = _G[name .. "Text"]
    local low = _G[name .. "Low"]
    local high = _G[name .. "High"]

    if low then
        low:SetText("10")
    end

    if high then
        high:SetText(L.unlimited)
    end

    if not label then
        return
    end

    local val = tonumber(GetCVar("LootBeamMaxDistance"))

    if not val or val <= 0 or val >= 200 then
        if slider and val and val <= 0 then
            slider:SetDisplayValue(200)
        end
        label:SetText(L.maxDistance .. ": " .. L.unlimited)
    else
        label:SetText(L.maxDistance .. ": " .. math.floor(val + 0.5) .. L.yardUnit)
    end
end

local function UpdateSparkleCountLabel()
    local name = PANEL .. "SparkleCount"
    local label = _G[name .. "Text"]
    local low = _G[name .. "Low"]
    local high = _G[name .. "High"]

    if low then
        low:SetText(L.off)
    end

    if high then
        high:SetText("32")
    end

    if not label then
        return
    end

    local val = math.floor((tonumber(GetCVar("LootBeamSparkleCount")) or 0) + 0.5)

    if val <= 0 then
        label:SetText(L.sparkleCount .. ": " .. L.off)
    else
        label:SetText(L.sparkleCount .. ": " .. val)
    end
end

local function PanelRefresh(self)
    BlizzardOptionsPanel_Refresh(self)
    UpdateQualityName()
    UpdateMaxDistanceLabel()
    UpdateSparkleCountLabel()
end

local panel = CreateFrame("Frame", PANEL, VideoOptionsFramePanelContainer)
panel.name = L.title
panel.options = {}

BlizzardOptionsPanel_OnLoad(panel, nil, nil, nil, PanelRefresh)
panel:Hide()

local title = panel:CreateFontString(nil, "ARTWORK", "GameFontNormalLarge")
title:SetPoint("TOPLEFT", 16, -16)
title:SetText(L.title)

local subtext = panel:CreateFontString(nil, "ARTWORK", "GameFontHighlightSmall")
subtext:SetPoint("TOPLEFT", title, "BOTTOMLEFT", 0, -8)
subtext:SetPoint("RIGHT", panel, "RIGHT", -16, 0)
subtext:SetJustifyH("LEFT")
subtext:SetText(L.subtext)

for index, entry in next, CHECK_BOXES do
    local column = index <= 2 and LEFT or RIGHT
    local row = index <= 2 and index - 1 or index - 3

    local box = CreateFrame("CheckButton", PANEL .. entry.suffix, panel, "OptionsSmallCheckButtonTemplate")
    box:SetPoint("TOPLEFT", column, BOX_TOP - row * BOX_STEP)
    box.type = CONTROLTYPE_CHECKBOX
    box.cvar = entry.cvar

    box.setFunc = function(value)
        BlizzardOptionsPanel_SetCVarSafe(entry.cvar, value)
    end

    BlizzardOptionsPanel_RegisterControl(box, panel)
    SetLabel(box, entry.label)
    box.tooltipText = L[entry.tip]
    panel.options[entry.cvar] = { text = L[entry.label], tooltip = L[entry.tip] }
end

for index, entry in next, SLIDERS do
    local column = index <= 4 and LEFT or RIGHT
    local row = index <= 4 and index - 1 or index - 5

    local slider = CreateFrame("Slider", PANEL .. entry.suffix, panel, "OptionsSliderTemplate")
    slider:SetPoint("TOPLEFT", column, SLIDER_TOP - row * SLIDER_STEP)
    slider:SetWidth(144)
    slider:SetMinMaxValues(entry.min, entry.max)
    slider:SetValueStep(entry.step)
    slider.type = CONTROLTYPE_SLIDER
    slider.cvar = entry.cvar

    slider.SetDisplayValue = slider.SetValue
    slider.SetValue = function(self, value)
        self:SetDisplayValue(value)
        BlizzardOptionsPanel_SetCVarSafe(entry.cvar, value)
    end

    BlizzardOptionsPanel_RegisterControl(slider, panel)
    SetLabel(slider, entry.label)
    slider.tooltipText = L[entry.tip]
    panel.options[entry.cvar] = {
        text = L[entry.label],
        tooltip = L[entry.tip],
        minValue = entry.min,
        maxValue = entry.max,
        valueStep = entry.step,
    }
end

local function SliderOnValueChanged(self, value)
    BlizzardOptionsPanel_SetCVarSafe(self.cvar, value)
    self.newValue = value

    if self.cvar == "LootBeamMinQuality" then
        UpdateQualityName()
    elseif self.cvar == "LootBeamMaxDistance" then
        UpdateMaxDistanceLabel()
    elseif self.cvar == "LootBeamSparkleCount" then
        UpdateSparkleCountLabel()
    end
end

for index, entry in next, SLIDERS do
    local slider = _G[PANEL .. entry.suffix]

    if slider then
        slider:SetScript("OnValueChanged", SliderOnValueChanged)
    end
end

BlizzardOptionsPanel_OnEvent(panel, "PLAYER_ENTERING_WORLD")
OptionsFrame_AddCategory(VideoOptionsFrame, panel)
)LUA";

void LootBeamOptionsRegister() {
    FrameScript_Execute(s_lootBeamStringsEN, "LootBeamOptionsStringsEN", nullptr);
    FrameScript_Execute(s_lootBeamStringsZH, "LootBeamOptionsStringsZH", nullptr);
    FrameScript_Execute(s_lootBeamOptionsScript, "LootBeamOptions", nullptr);
}
