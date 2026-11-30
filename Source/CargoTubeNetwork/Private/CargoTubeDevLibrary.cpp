#include "CargoTubeDevLibrary.h"

#include "UObject/UnrealType.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Components/PanelWidget.h"
#include "Components/PanelSlot.h"
#include "Components/Widget.h"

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

namespace
{
	/** Every property declared below `stopAt` whose value differs from the class default, as "Name=Value". */
	FString ChangedProps(UObject* obj, UClass* stopAt)
	{
		if (!obj) return FString();
		TArray<FString> out;
		UObject* def = obj->GetClass()->GetDefaultObject();
		for (TFieldIterator<FProperty> it(obj->GetClass()); it; ++it)
		{
			if (it->GetOwnerClass() && stopAt && !it->GetOwnerClass()->IsChildOf(stopAt)) continue;
			if (CastField<FMulticastDelegateProperty>(*it) || CastField<FDelegateProperty>(*it)) continue;
			const void* v = it->ContainerPtrToValuePtr<void>(obj);
			const void* d = it->ContainerPtrToValuePtr<void>(def);
			if (it->Identical(v, d)) continue;
			FString text;
			it->ExportTextItem_Direct(text, v, nullptr, obj, PPF_None);
			if (text.Len() > 160) text = text.Left(160) + TEXT("...");
			out.Add(it->GetName() + TEXT("=") + text);
		}
		return FString::Join(out, TEXT(" | "));
	}

	void DumpWidget(UWidget* w, int32 depth, TArray<FString>& out)
	{
		if (!w) return;
		FString line = FString::ChrN(depth * 2, TEXT(' ')) + w->GetName() + TEXT(" [") + w->GetClass()->GetName() + TEXT("]");
		const FString own = ChangedProps(w, UWidget::StaticClass());
		if (!own.IsEmpty()) line += TEXT("  {") + own + TEXT("}");
		if (w->Slot)
		{
			const FString slot = ChangedProps(w->Slot, UPanelSlot::StaticClass());
			line += TEXT("  slot<") + w->Slot->GetClass()->GetName() + TEXT(">") + (slot.IsEmpty() ? FString() : TEXT("{") + slot + TEXT("}"));
		}
		out.Add(line);
		if (UPanelWidget* panel = Cast<UPanelWidget>(w))
			for (int32 i = 0; i < panel->GetChildrenCount(); ++i) DumpWidget(panel->GetChildAt(i), depth + 1, out);
	}
}

TArray<FString> UCargoTubeDevLibrary::DumpWidgetTree(UClass* cls)
{
	TArray<FString> out;
	UWidgetBlueprintGeneratedClass* wbp = Cast<UWidgetBlueprintGeneratedClass>(cls);
	UWidgetTree* tree = wbp ? wbp->GetWidgetTreeArchetype() : nullptr;
	if (!tree) { out.Add(TEXT("(no widget tree)")); return out; }
	DumpWidget(tree->RootWidget, 0, out);
	// The class defaults of the Blueprint variables (designer settings such as button sizes).
	UObject* cdo = cls->GetDefaultObject();
	for (TFieldIterator<FProperty> it(cls, EFieldIteratorFlags::ExcludeSuper); it; ++it)
	{
		if (CastField<FMulticastDelegateProperty>(*it) || CastField<FDelegateProperty>(*it)) continue;
		FString text;
		it->ExportTextItem_Direct(text, it->ContainerPtrToValuePtr<void>(cdo), nullptr, cdo, PPF_None);
		if (text.Len() > 200) text = text.Left(200) + TEXT("...");
		out.Add(TEXT("var ") + it->GetName() + TEXT(" = ") + text);
	}
	return out;
}
