using UnrealBuildTool;

public class CargoTubeNetwork : ModuleRules
{
	public CargoTubeNetwork(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;
		// Each .cpp keeps file-local helpers (palette colours, small formatters) in anonymous namespaces under short
		// names; unity builds glue files together and those collide. The module is small, so build files separately.
		bUseUnity = false;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject",
			"Engine",
			"UMG", "Slate", "SlateCore", "InputCore", "EnhancedInput",   // station UI
			"AkAudio",   // base-game Wwise sounds
			"Niagara",   // pod highlight beam
		});

		// Header stubs
		PublicDependencyModuleNames.AddRange(new string[] {
			"DummyHeaders",
		});

		PublicDependencyModuleNames.AddRange(new string[] {"FactoryGame", "SML", "AbstractInstance"});
	}
}
