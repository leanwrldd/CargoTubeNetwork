using UnrealBuildTool;

public class CargoTubeNetwork : ModuleRules
{
	public CargoTubeNetwork(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;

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
