#pragma once
#include "CoreMinimal.h"
#include "Misc/FileHelper.h"

// Shipping may omit logs, and a graceful exit on Windows can return zero even on failure.
// A fresh run ID lets the verifier require a positive result from this exact process.
inline void FinishFlowIOAcceptance(const TCHAR* Level,bool bPassed)
{
    FString Token;
    FGuid Run;
    if (bPassed && FParse::Value(FCommandLine::Get(),TEXT("FlowIOProof="),Token))
    {
        bPassed=FGuid::ParseExact(Token,EGuidFormats::Digits,Run);
        if (bPassed)
        {
            const FString File=FString(FPlatformProcess::UserTempDir()) /
                (TEXT("FlowIO-")+Run.ToString(EGuidFormats::Digits)+TEXT(".pass"));
            bPassed=FFileHelper::SaveStringToFile(Level,*File,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
                &IFileManager::Get(),FILEWRITE_NoReplaceExisting);
        }
    }
    FPlatformMisc::RequestExitWithStatus(false,bPassed ? 0 : 1);
}
