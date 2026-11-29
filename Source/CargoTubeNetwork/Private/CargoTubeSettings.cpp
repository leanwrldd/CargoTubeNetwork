#include "CargoTubeSettings.h"

#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"
#include "FGSchematic.h"
#include "FGSchematicManager.h"
#include "Configuration/ConfigManager.h"
#include "Configuration/Properties/ConfigPropertyBool.h"
#include "Configuration/Properties/ConfigPropertyFloat.h"
#include "Configuration/Properties/ConfigPropertySection.h"
#include "Configuration/Properties/WidgetExtension/CP_Bool.h"
#include "Configuration/Properties/WidgetExtension/CP_Float.h"
#include "Configuration/Properties/WidgetExtension/CP_Section.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

namespace
{
	const TCHAR* const CargoTubeModReference = TEXT("CargoTubeNetwork");
	constexpr float KmhToCmPerSec = 100000.f / 3600.f;

	// The bare native UConfigProperty* classes register and save fine but render no widget in the mod settings
	// menu; the widget logic only exists on SML's Blueprint subclasses.
	UClass* LoadSettingsPropertyClass(const TCHAR* path, UClass* nativeFallback)
	{
		UClass* loaded = StaticLoadClass(UConfigProperty::StaticClass(), nullptr, path);
		if (!loaded)
		{
			UE_LOG(LogCargoTube, Error, TEXT("Could not load %s; the setting will not show in the mod settings menu"), path);
			return nativeFallback;
		}
		return loaded;
	}

	UClass* SettingsFloatClass()
	{
		static UClass* cls = LoadSettingsPropertyClass(
			TEXT("/SML/Interface/UI/Menu/Mods/ConfigProperties/BP_ConfigPropertyFloat.BP_ConfigPropertyFloat_C"), UConfigPropertyFloat::StaticClass());
		return cls;
	}

	UClass* SettingsBoolClass()
	{
		static UClass* cls = LoadSettingsPropertyClass(
			TEXT("/SML/Interface/UI/Menu/Mods/ConfigProperties/BP_ConfigPropertyBool.BP_ConfigPropertyBool_C"), UConfigPropertyBool::StaticClass());
		return cls;
	}

	UClass* SettingsSectionClass()
	{
		static UClass* cls = LoadSettingsPropertyClass(
			TEXT("/SML/Interface/UI/Menu/Mods/ConfigProperties/BP_ConfigPropertySection.BP_ConfigPropertySection_C"), UConfigPropertySection::StaticClass());
		return cls;
	}

	UCP_Section* AddSection(UObject* outer, UConfigPropertySection* parent, const TCHAR* key, const TCHAR* title)
	{
		UCP_Section* section = NewObject<UCP_Section>(outer, SettingsSectionClass(), key);
		section->WidgetType = ECP_SectionWidgetType::CPS_Vertical;   // CPS_Horizontal (the default) puts every field on one line
		if (title)
		{
			section->DisplayName = FText::FromString(title);
			section->HasHeader = true;
			section->HeaderText = FText::FromString(title);
		}
		if (parent) parent->SectionProperties.Add(key, section);
		return section;
	}

	// MinValue/MaxValue default to 0 on UCP_Float, which marks every nonzero value out of range.
	void AddFloat(UConfigPropertySection* section, const TCHAR* key, const TCHAR* name, const TCHAR* tooltip, float value, float minValue, float maxValue)
	{
		UCP_Float* property = NewObject<UCP_Float>(section, SettingsFloatClass(), key);
		property->DisplayName = FText::FromString(name);
		property->Tooltip = FText::FromString(tooltip);
		property->DefaultValue = value;
		property->Value = value;
		property->WidgetType = ECP_FloatWidgetType::CPF_Spinbox;
		property->MinValue = minValue;
		property->MaxValue = maxValue;
		property->bRequiresWorldReload = false;   // otherwise only editable from the main menu
		section->SectionProperties.Add(key, property);
	}

	[[maybe_unused]] void AddBool(UConfigPropertySection* section, const TCHAR* key, const TCHAR* name, const TCHAR* tooltip, bool value)
	{
		UCP_Bool* property = NewObject<UCP_Bool>(section, SettingsBoolClass(), key);
		property->DisplayName = FText::FromString(name);
		property->Tooltip = FText::FromString(tooltip);
		property->DefaultValue = value;
		property->Value = value;
		property->bRequiresWorldReload = false;
		section->SectionProperties.Add(key, property);
	}

	float ReadFloat(const UConfigPropertySection* section, const TCHAR* key, float fallback, float minValue, float maxValue)
	{
		const UConfigPropertyFloat* property = section ? Cast<UConfigPropertyFloat>(section->SectionProperties.FindRef(key)) : nullptr;
		return FMath::Clamp(property ? property->Value : fallback, minValue, maxValue);
	}

	[[maybe_unused]] bool ReadBool(const UConfigPropertySection* section, const TCHAR* key, bool fallback)
	{
		const UConfigPropertyBool* property = section ? Cast<UConfigPropertyBool>(section->SectionProperties.FindRef(key)) : nullptr;
		return property ? property->Value : fallback;
	}

	/**
	 * Highest purchased level of a research upgrade line: Research_CargoTube_<line>1..3. Levels are bought in order
	 * (each node's parent is the level below), but count up to the first missing one anyway.
	 */
	int32 ResearchLevel(AFGSchematicManager* schematics, const TCHAR* line)
	{
		if (!schematics) return 0;
		int32 level = 0;
		for (int32 i = 1; i <= CargoTube::ResearchUpgradeLevels; ++i)
		{
			const FString name = FString::Printf(TEXT("Research_CargoTube_%s%d"), line, i);
			const FString path = FString::Printf(TEXT("/CargoTubeNetwork/Research/%s.%s_C"), *name, *name);
			const TSubclassOf<UFGSchematic> schematic = LoadClass<UFGSchematic>(nullptr, *path);
			if (!schematic || !schematics->IsSchematicPurchased(schematic)) break;
			level = i;
		}
		return level;
	}

	const UConfigPropertySection* SubSection(const UConfigPropertySection* root, const TCHAR* key)
	{
		return root ? Cast<UConfigPropertySection>(root->SectionProperties.FindRef(key)) : nullptr;
	}
}

UCargoTubeConfiguration::UCargoTubeConfiguration(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ConfigId.ModReference = CargoTubeModReference;
	DisplayName = FText::FromString(TEXT("CargoTube Network"));
	Description = FText::FromString(TEXT("Pod motion, pod and station capacity, and station power. Changes apply within a second. In multiplayer the host's settings are used. These are base values: the CargoTube Network upgrades in the MAM raise top speed, acceleration, braking and pod capacity on top of them."));

	const FCargoTubeSettings d;
	UCP_Section* root = AddSection(this, nullptr, TEXT("RootSection"), nullptr);
	RootSection = root;

	UCP_Section* pods = AddSection(root, root, TEXT("Pods"), TEXT("Pods"));
	AddFloat(pods, TEXT("BaseTopSpeedKmh"), TEXT("Base Top Speed (km/h)"),
		TEXT("Fastest a pod travels on a straight run."), d.PodMaxSpeedCmPerSec / KmhToCmPerSec, 10.f, 2000.f);
	AddFloat(pods, TEXT("BaseTimeToTopSpeed"), TEXT("Base Time to Top Speed (s)"),
		TEXT("Seconds a pod takes to go from standing still to top speed."), d.PodSecondsToTopSpeed, 0.5f, 120.f);
	AddFloat(pods, TEXT("Braking"), TEXT("Braking (m/s^2)"),
		TEXT("How quickly a pod slows for the pod ahead and for stations. Bends never slow a pod."), d.PodDecelCmPerSec2 / 100.f, 0.5f, 200.f);
	AddFloat(pods, TEXT("CapacityStacks"), TEXT("Cargo Capacity (stacks)"),
		TEXT("How many stacks of its item a pod carries per trip. Whole numbers."), static_cast<float>(d.PodCapacityStacks), 1.f, 100.f);
	// New key (was TransferSeconds, default 3 s): a config saved with the old default must not keep the short rest.
	AddFloat(pods, TEXT("RestSeconds"), TEXT("Base Pod Rest Time (s)"),
		TEXT("Loading and unloading are instant; a pod rests this long at every stop instead. At the supplier it rests in the dock after loading (holding that dock). At home it rests in its bay after unloading, and a rested pod further up goes past resting ones. MAM research shortens it (30 s base: 20 / 10 / 5 s). A station without power holds a docked pod until power returns."), d.PodTransferSeconds, 0.f, 300.f);
	AddFloat(pods, TEXT("DockSeconds"), TEXT("Docking Time (s)"),
		TEXT("How long a pod takes to move between the tube and the inside of a station, each way."), d.PodDockSeconds, 0.2f, 10.f);

	UCP_Section* stations = AddSection(root, root, TEXT("Stations"), TEXT("Stations"));
	AddFloat(stations, TEXT("InventorySlots"), TEXT("Inventory Slots"),
		TEXT("Inventory size of every station. Lowering it never deletes items: a station keeps any extra slots that still hold something."),
		static_cast<float>(d.StationInventorySlots), 1.f, 200.f);
	AddFloat(stations, TEXT("InventorySlotsPerModule"), TEXT("Inventory Slots per Module"),
		TEXT("Slots each Cargo Tube Station Module adds to the station it is stacked on. Removing a module never deletes items."),
		static_cast<float>(d.StationModuleInventorySlots), 0.f, 200.f);
	// New keys (were PowerMW / PowerOnlyWhileTransferring): a config saved with the old 0 MW default must not keep power off.
	AddFloat(stations, TEXT("ActivePowerMW"), TEXT("Active Station Power (MW)"),
		TEXT("Power a station draws while active: a pod loading or unloading in it, or one of its own pods out on a trip. Idle stations draw nothing. 0 = stations need no power. Above 0, a station must be wired to a powered grid, and pods cannot load or unload at a station without power."),
		d.StationPowerMW, 0.f, 1000.f);
	AddFloat(stations, TEXT("ActivePowerPerModuleMW"), TEXT("Active Module Power (MW)"),
		TEXT("Extra power for each active module on top of the station's. Each module adds one pod; a module is active while that pod is out working, idle modules draw nothing."),
		d.StationModulePowerMW, 0.f, 1000.f);
}

const FCargoTubeSettings& FCargoTubeSettings::Get(const UObject* worldContext)
{
	static FCargoTubeSettings cached;
	static double nextReadAt = 0.0;
	const double now = FPlatformTime::Seconds();
	if (now < nextReadAt) return cached;

	const UWorld* world = worldContext ? worldContext->GetWorld() : nullptr;
	const UGameInstance* gameInstance = world ? world->GetGameInstance() : nullptr;
	const UConfigManager* configManager = gameInstance ? gameInstance->GetSubsystem<UConfigManager>() : nullptr;
	if (!configManager) return cached;   // try again next call
	nextReadAt = now + 1.0;

	FConfigId configId;
	configId.ModReference = CargoTubeModReference;
	const UConfigPropertySection* root = configManager->GetConfigurationRootSection(configId);
	const UConfigPropertySection* pods = SubSection(root, TEXT("Pods"));
	const UConfigPropertySection* stations = SubSection(root, TEXT("Stations"));

	const FCargoTubeSettings d;
	FCargoTubeSettings s;
	s.PodMaxSpeedCmPerSec = ReadFloat(pods, TEXT("BaseTopSpeedKmh"), d.PodMaxSpeedCmPerSec / KmhToCmPerSec, 10.f, 2000.f) * KmhToCmPerSec;
	s.PodSecondsToTopSpeed = ReadFloat(pods, TEXT("BaseTimeToTopSpeed"), d.PodSecondsToTopSpeed, 0.5f, 120.f);
	s.PodAccelCmPerSec2 = s.PodMaxSpeedCmPerSec / s.PodSecondsToTopSpeed;
	s.PodDecelCmPerSec2 = ReadFloat(pods, TEXT("Braking"), d.PodDecelCmPerSec2 / 100.f, 0.5f, 200.f) * 100.f;
	s.PodCapacityStacks = FMath::RoundToInt(ReadFloat(pods, TEXT("CapacityStacks"), static_cast<float>(d.PodCapacityStacks), 1.f, 100.f));
	s.PodTransferSeconds = ReadFloat(pods, TEXT("RestSeconds"), d.PodTransferSeconds, 0.f, 300.f);
	s.PodDockSeconds = ReadFloat(pods, TEXT("DockSeconds"), d.PodDockSeconds, 0.2f, 10.f);
	s.StationInventorySlots = FMath::RoundToInt(ReadFloat(stations, TEXT("InventorySlots"), static_cast<float>(d.StationInventorySlots), 1.f, 200.f));
	s.StationModuleInventorySlots = FMath::RoundToInt(ReadFloat(stations, TEXT("InventorySlotsPerModule"), static_cast<float>(d.StationModuleInventorySlots), 0.f, 200.f));
	s.StationPowerMW = ReadFloat(stations, TEXT("ActivePowerMW"), d.StationPowerMW, 0.f, 1000.f);
	s.StationModulePowerMW = ReadFloat(stations, TEXT("ActivePowerPerModuleMW"), d.StationModulePowerMW, 0.f, 1000.f);

	// MAM research upgrades on top of the settings (CargoTubeConstants.h "MAM research upgrades").
	AFGSchematicManager* schematics = world ? AFGSchematicManager::Get(const_cast<UWorld*>(world)) : nullptr;
	s.SpeedLevel = ResearchLevel(schematics, TEXT("Speed"));
	s.AccelLevel = ResearchLevel(schematics, TEXT("Acceleration"));
	s.PodCapacityLevel = ResearchLevel(schematics, TEXT("PodCapacity"));
	s.BrakingLevel = ResearchLevel(schematics, TEXT("Braking"));
	s.RestLevel = ResearchLevel(schematics, TEXT("RestTime"));
	s.PodMaxSpeedCmPerSec *= CargoTube::ResearchSpeedScale[s.SpeedLevel];
	s.PodSecondsToTopSpeed /= CargoTube::ResearchAccelTimeDivisor[s.AccelLevel];
	s.PodAccelCmPerSec2 = s.PodMaxSpeedCmPerSec / s.PodSecondsToTopSpeed;   // to the upgraded top speed
	s.PodDecelCmPerSec2 *= CargoTube::ResearchBrakingScale[s.BrakingLevel];
	s.PodTransferSeconds /= CargoTube::ResearchRestDivisor[s.RestLevel];
	s.PodCapacityStacks *= CargoTube::ResearchPodStacksScale[s.PodCapacityLevel];

	// Log only when something changed (string compare: a struct Memcmp would also see padding bytes).
	static FString lastLogged;
	const FString summary = FString::Printf(TEXT("top speed %.0f km/h, 0 to top in %.1f s (accel %.1f), brake %.1f m/s^2, %d stack(s)/pod, rest %.1f s, dock %.1f s, %d station slots (+%d per module), power %.1f MW active (+%.1f per active module); research speed %d, accel %d, pod capacity %d, braking %d, rest %d"),
		s.PodMaxSpeedCmPerSec / KmhToCmPerSec, s.PodSecondsToTopSpeed, s.PodAccelCmPerSec2 / 100.f, s.PodDecelCmPerSec2 / 100.f,
		s.PodCapacityStacks, s.PodTransferSeconds, s.PodDockSeconds, s.StationInventorySlots, s.StationModuleInventorySlots, s.StationPowerMW,
		s.StationModulePowerMW, s.SpeedLevel, s.AccelLevel, s.PodCapacityLevel, s.BrakingLevel, s.RestLevel);
	if (summary != lastLogged)
	{
		UE_LOG(LogCargoTube, Log, TEXT("Settings%s: %s"), root ? TEXT("") : TEXT(" (config not found, defaults)"), *summary);
		lastLogged = summary;
	}
	cached = s;
	return cached;
}
