#include "CargoTubeDevLibrary.h"

#include "UObject/UnrealType.h"

namespace
{
	FString Describe(const UFunction* fn)
	{
		TArray<FString> params;
		FString ret;
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
		{
			FString type = it->GetCPPType();
			if (const FStructProperty* st = CastField<FStructProperty>(*it)) type = st->Struct->GetName();
			else if (const FObjectPropertyBase* o = CastField<FObjectPropertyBase>(*it)) type = o->PropertyClass->GetName() + TEXT("*");
			else if (const FByteProperty* b = CastField<FByteProperty>(*it); b && b->Enum) type = b->Enum->GetName();
			else if (const FEnumProperty* e = CastField<FEnumProperty>(*it)) type = e->GetEnum()->GetName();
			if (it->HasAnyPropertyFlags(CPF_ReturnParm)) { ret = type; continue; }
			params.Add(FString::Printf(TEXT("%s%s %s"), it->HasAnyPropertyFlags(CPF_OutParm | CPF_ReferenceParm) ? TEXT("out ") : TEXT(""), *type, *it->GetName()));
		}
		return FString::Printf(TEXT("%s(%s)%s"), *fn->GetName(), *FString::Join(params, TEXT(", ")), ret.IsEmpty() ? TEXT("") : *(TEXT(" -> ") + ret));
	}
}

FString UCargoTubeDevLibrary::DescribeFunction(UClass* cls, FName functionName)
{
	const UFunction* fn = cls ? cls->FindFunctionByName(functionName) : nullptr;
	return fn ? Describe(fn) : FString();
}

TArray<FString> UCargoTubeDevLibrary::ListFunctions(UClass* cls, const FString& filter)
{
	TArray<FString> out;
	if (!cls) return out;
	for (TFieldIterator<UFunction> it(cls, EFieldIteratorFlags::ExcludeSuper); it; ++it)
		if (filter.IsEmpty() || it->GetName().Contains(filter)) out.Add(Describe(*it));
	return out;
}

FString UCargoTubeDevLibrary::DescribeProperty(UClass* cls, FName propertyName)
{
	const FProperty* prop = cls ? cls->FindPropertyByName(propertyName) : nullptr;
	if (!prop) return FString();
	if (const FStructProperty* st = CastField<FStructProperty>(prop)) return st->Struct->GetName();
	if (const FObjectPropertyBase* o = CastField<FObjectPropertyBase>(prop)) return o->PropertyClass->GetName() + TEXT("*");
	return prop->GetCPPType();
}
