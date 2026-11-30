#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "CargoTubeDevLibrary.generated.h"

/**
 * Reflection helpers for the headless scripts (Scripts/check_station_ui.py). Python cannot list a UFunction's
 * parameters, which the station window needs to know before it binds to or calls vanilla Blueprint functions
 * and event dispatchers by name.
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeDevLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** "Name(Type param, ...) -> Ret", or an empty string if `cls` has no such function. */
	UFUNCTION(BlueprintCallable, Category = "CargoTube|Dev")
	static FString DescribeFunction(UClass* cls, FName functionName);

	/** Every function on `cls` (not its parents) whose name contains `filter`, one DescribeFunction line each. */
	UFUNCTION(BlueprintCallable, Category = "CargoTube|Dev")
	static TArray<FString> ListFunctions(UClass* cls, const FString& filter);

	/** "Type" of a property on `cls`, or empty. */
	UFUNCTION(BlueprintCallable, Category = "CargoTube|Dev")
	static FString DescribeProperty(UClass* cls, FName propertyName);

	/** A widget Blueprint class's designer tree, one indented line per widget with its slot and key properties. */
	UFUNCTION(BlueprintCallable, Category = "CargoTube|Dev")
	static TArray<FString> DumpWidgetTree(UClass* cls);
};
