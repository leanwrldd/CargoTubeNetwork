#include "CargoTubeFluidStationModule.h"

#include "CargoTubeConstants.h"
#include "CargoTubeFluidStation.h"
#include "FGPipeConnectionFactory.h"

FVector ACargoTubeFluidStationModule::PipePortLocation()
{
	return FVector(0.f, CargoTube::StationDepthCm * 0.5f, CargoTube::FluidStationModulePipeZCm);
}

ACargoTubeFluidStationModule::ACargoTubeFluidStationModule(const FObjectInitializer& ObjectInitializer)
	// No belt port: the base class creates Input1 / Output1 as optional subobjects, skipped here.
	: Super(ObjectInitializer.DoNotCreateDefaultSubobject(TEXT("Input1")).DoNotCreateDefaultSubobject(TEXT("Output1")))
{
	mPipePort = CreateDefaultSubobject<UFGPipeConnectionFactory>(TEXT("PipeIn1"));
	mPipePort->SetupAttachment(RootComponent);
	mPipePort->SetRelativeLocationAndRotation(PipePortLocation(), FRotator(0.f, 90.f, 0.f));
	mPipePort->SetPipeConnectionType(EPipeConnectionType::PCT_ANY);   // the station sets it from its mode
	ACargoTubeFluidStation::SetPortFluidBoxVolume(mPipePort, ACargoTubeFluidStation::PortFluidBoxM3);
}
