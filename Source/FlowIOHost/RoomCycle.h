#pragma once
#include "CoreMinimal.h"

class FRoomCycle
{
    enum class EPhase { Start, Leaving, Returning, Checking, Factory, TravelBack, Final };
    EPhase Phase=EPhase::Start;
    double Started=FPlatformTime::Seconds();
    double ReadyAt=0;
    int32 Cycle=0;
    FName West,East;
    TArray<uint8> Bytes;
    bool Fail(const TCHAR* What);
public:
    bool Passed=false;
    bool Tick(UWorld* W);
};
