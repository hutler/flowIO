#pragma once
#include "FactoryDemo.h"
#include "Engine/TriggerBox.h"
#include "MissionDemo.generated.h"

UCLASS()
class AMissionExit : public ATriggerBox
{
    GENERATED_BODY()
public:
    AMissionExit();
    UPROPERTY(VisibleAnywhere) TObjectPtr<UFlowIOComponent> IO;
    virtual void NotifyActorBeginOverlap(AActor* Other) override;
};

UCLASS()
class AMissionHUD : public AHUD
{
    GENERATED_BODY()
    virtual void DrawHUD() override;
    virtual void Tick(float DeltaSeconds) override;
};

UCLASS()
class AMissionMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    AMissionMode();
};
