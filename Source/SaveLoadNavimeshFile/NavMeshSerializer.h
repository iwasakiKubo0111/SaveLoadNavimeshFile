#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"          // ← 変更
#include "NavMesh/RecastNavMesh.h"
#include "NavMeshSerializer.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnNavMeshSaveComplete);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnNavMeshLoadComplete);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnNavMeshOperationFailed);

UCLASS()                                  // ← 変更
class SAVELOADNAVIMESHFILE_API ANavMeshSerializer : public AActor  // ← 変更
{
    GENERATED_BODY()

public:
    ANavMeshSerializer();                 // ← 変更

    UFUNCTION(BlueprintCallable, Category = "NavMesh")
    void SaveNavMeshWhenReady(const FString& StageID);

    UFUNCTION(BlueprintCallable, Category = "NavMesh")
    void LoadAndApplyNavMesh(const FString& StageID, FVector StageOffset = FVector::ZeroVector);

    UFUNCTION(BlueprintCallable, Category = "NavMesh")
    bool HasSavedNavMesh(const FString& StageID) const;

    UPROPERTY(BlueprintAssignable, Category = "NavMesh")
    FOnNavMeshSaveComplete OnSaveComplete;

    UPROPERTY(BlueprintAssignable, Category = "NavMesh")
    FOnNavMeshLoadComplete OnLoadComplete;

    UPROPERTY(BlueprintAssignable, Category = "NavMesh")
    FOnNavMeshOperationFailed OnOperationFailed;

private:
    void SaveNavMesh(const FString& StageID);
    ARecastNavMesh* GetRecastNavMesh() const;
    FString GetNavDataFilePath(const FString& StageID) const;
    void DisableNavMeshAutoRebuild(ARecastNavMesh* NavMesh) const;


    UFUNCTION(BlueprintCallable, Category = "NavMesh")
    void EnableNavMeshDynamicRebuild();

    UFUNCTION()
    void OnNavBuildFinished(ANavigationData* NavData);

    FTimerHandle RegistrationWaitHandle;
    void OnNavDataRegistrationComplete();

    FString PendingSaveStageID;
};