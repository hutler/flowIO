#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "FlowIOTypes.generated.h"

UENUM(BlueprintType)
enum class EFlowIOType : uint8
{
    Bool, Integer, Float, Name, String, GameplayTag
};

USTRUCT(BlueprintType)
struct FLOWIO_API FFlowIOValue
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO")
    EFlowIOType Type = EFlowIOType::Bool;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO", meta=(EditCondition="Type == EFlowIOType::Bool", EditConditionHides))
    bool BoolValue = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO", meta=(EditCondition="Type == EFlowIOType::Integer", EditConditionHides))
    int32 IntValue = 0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO", meta=(EditCondition="Type == EFlowIOType::Float", EditConditionHides))
    float FloatValue = 0.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO", meta=(EditCondition="Type == EFlowIOType::Name", EditConditionHides))
    FName NameValue;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO", meta=(EditCondition="Type == EFlowIOType::String", EditConditionHides))
    FString StringValue;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO", meta=(EditCondition="Type == EFlowIOType::GameplayTag", EditConditionHides))
    FGameplayTag TagValue;

    FString Display() const
    {
        switch (Type)
        {
        case EFlowIOType::Bool: return BoolValue ? TEXT("true") : TEXT("false");
        case EFlowIOType::Integer: return LexToString(IntValue);
        case EFlowIOType::Float: return FString::SanitizeFloat(FloatValue);
        case EFlowIOType::Name: return NameValue.ToString();
        case EFlowIOType::String: return StringValue;
        case EFlowIOType::GameplayTag: return TagValue.IsValid() ? TagValue.ToString() : FString();
        }
        return FString();
    }
};

USTRUCT(BlueprintType)
struct FLOWIO_API FFlowIOPayload
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO")
    TMap<FName, FFlowIOValue> Fields;
};

USTRUCT(BlueprintType)
struct FLOWIO_API FFlowIOPort
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO")
    FName Id;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO")
    TMap<FName, EFlowIOType> Fields;

    // Opt in only for inputs that set a value and are safe to repeat.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO")
    bool bIdempotent = false;

    bool Accepts(const FFlowIOPayload& Data) const
    {
        if (Id.IsNone() || Fields.Num() != Data.Fields.Num()) return false;
        for (const auto& Pair : Fields)
        {
            const FFlowIOValue* Value = Data.Fields.Find(Pair.Key);
            if (Pair.Key.IsNone() || !Value || Value->Type != Pair.Value) return false;
        }
        return true;
    }
};

USTRUCT(BlueprintType)
struct FLOWIO_API FFlowIOEvent
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category="FlowIO")
    FGuid ChainId;

    UPROPERTY(BlueprintReadOnly, Category="FlowIO")
    FName SourceName;

    UPROPERTY(BlueprintReadOnly, Category="FlowIO")
    FName SourceScope;

    UPROPERTY(BlueprintReadOnly, Category="FlowIO")
    FName Output;

    UPROPERTY(BlueprintReadOnly, Category="FlowIO")
    TWeakObjectPtr<AActor> Source;

    UPROPERTY(BlueprintReadOnly, Category="FlowIO")
    TWeakObjectPtr<AActor> Instigator;

    UPROPERTY(BlueprintReadOnly, Category="FlowIO")
    FFlowIOPayload Data;
};

USTRUCT(BlueprintType)
struct FLOWIO_API FFlowIODelivery
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category="FlowIO")
    int32 Matched = 0;

    UPROPERTY(BlueprintReadOnly, Category="FlowIO")
    int32 Delivered = 0;

    UPROPERTY(BlueprintReadOnly, Category="FlowIO")
    int32 Skipped = 0;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FFlowIOOutput, const FFlowIOEvent&, Event);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FFlowIOInput, FName, Input, const FFlowIOEvent&, Event);
DECLARE_MULTICAST_DELEGATE_OneParam(FFlowIONativeOutput, const FFlowIOEvent&);
DECLARE_MULTICAST_DELEGATE_TwoParams(FFlowIONativeInput, FName, const FFlowIOEvent&);
