#include "NavMeshSerializer.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h" // ← 追加
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"

ANavMeshSerializer::ANavMeshSerializer()
{
    PrimaryActorTick.bCanEverTick = false;
}

//----------------------------------------------------------------------//
// ユーティリティ
//----------------------------------------------------------------------//

ARecastNavMesh* ANavMeshSerializer::GetRecastNavMesh() const
{
    UNavigationSystemV1* NavSys =
        FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    if (!NavSys)
    {
        UE_LOG(LogTemp, Error,
            TEXT("NavMeshSerializer: NavigationSystem not found"));
        return nullptr;
    }

    ARecastNavMesh* NavMesh =
        Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance());
    if (!NavMesh)
    {
        UE_LOG(LogTemp, Error,
            TEXT("NavMeshSerializer: RecastNavMesh not found"));
    }
    return NavMesh;
}

FString ANavMeshSerializer::GetNavDataFilePath(const FString& StageID) const
{
    return FPaths::ProjectSavedDir() / TEXT("Stages") / StageID + TEXT(".navdata");
}

bool ANavMeshSerializer::HasSavedNavMesh(const FString& StageID) const
{
    return FPaths::FileExists(GetNavDataFilePath(StageID));
}

void ANavMeshSerializer::DisableNavMeshAutoRebuild(ARecastNavMesh* NavMesh) const
{
    UNavigationSystemV1* NavSys =
        FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    if (NavSys)
    {
        // CancelBuild()はGeneratorを破壊するため呼ばない
        // OctreeLockのみで自動リビルドを抑制する
        NavSys->SetNavigationOctreeLock(true);
    }
}

void ANavMeshSerializer::EnableNavMeshDynamicRebuild()
{
    ARecastNavMesh* NavMesh = GetRecastNavMesh();
    if (!NavMesh)
    {
        UE_LOG(LogTemp, Error,
            TEXT("NavMeshSerializer: RecastNavMesh not found"));
        return;
    }

    UNavigationSystemV1* NavSys =
        FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    if (!NavSys)
    {
        UE_LOG(LogTemp, Error,
            TEXT("NavMeshSerializer: NavigationSystem not found"));
        return;
    }

    // OctreeLockを解除
    NavSys->SetNavigationOctreeLock(false);

    // Generatorを再構築（CancelBuildで破壊されている場合に備える）
    NavMesh->ConditionalConstructGenerator();

    // ビルドを再開
    NavSys->Build();

    UE_LOG(LogTemp, Log,
        TEXT("NavMeshSerializer: Dynamic rebuild enabled."));
}

//----------------------------------------------------------------------//
// 保存
//----------------------------------------------------------------------//

void ANavMeshSerializer::SaveNavMeshWhenReady(const FString& StageID)
{
    UNavigationSystemV1* NavSys =
        FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    if (!NavSys)
    {
        UE_LOG(LogTemp, Error,
            TEXT("NavMeshSerializer: NavigationSystem not found"));
        OnOperationFailed.Broadcast();
        return;
    }

    if (!NavSys->IsNavigationBuildInProgress())
    {
        SaveNavMesh(StageID);
        return;
    }

    UE_LOG(LogTemp, Log,
        TEXT("NavMeshSerializer: NavMesh building in progress. "
            "Will save automatically when build completes."));

    PendingSaveStageID = StageID;
    NavSys->OnNavigationGenerationFinishedDelegate.AddDynamic(
        this, &ANavMeshSerializer::OnNavBuildFinished);
}

void ANavMeshSerializer::OnNavBuildFinished(ANavigationData* NavData)
{
    UNavigationSystemV1* NavSys =
        FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    if (NavSys)
    {
        NavSys->OnNavigationGenerationFinishedDelegate.RemoveDynamic(
            this, &ANavMeshSerializer::OnNavBuildFinished);
    }

    SaveNavMesh(PendingSaveStageID);
    PendingSaveStageID.Empty();
}

void ANavMeshSerializer::SaveNavMesh(const FString& StageID)
{
    ARecastNavMesh* NavMesh = GetRecastNavMesh();
    if (!NavMesh)
    {
        OnOperationFailed.Broadcast();
        return;
    }

    // FObjectAndNameAsStringProxyArchive でUObject参照に対応
    TArray<uint8> NavMeshData;
    FMemoryWriter MemWriter(NavMeshData, /*bIsPersistent=*/true);
    FObjectAndNameAsStringProxyArchive Writer(MemWriter, /*bInLoadIfFindFails=*/false);
    NavMesh->Serialize(Writer);

    if (NavMeshData.Num() == 0)
    {
        UE_LOG(LogTemp, Error,
            TEXT("NavMeshSerializer: Serialized data is empty. "
                "NavMesh may not be built yet."));
        OnOperationFailed.Broadcast();
        return;
    }

    const FString FilePath = GetNavDataFilePath(StageID);
    const FString SaveDir = FPaths::GetPath(FilePath);
    IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
    if (!PlatformFile.DirectoryExists(*SaveDir))
    {
        PlatformFile.CreateDirectoryTree(*SaveDir);
    }

    if (FFileHelper::SaveArrayToFile(NavMeshData, *FilePath))
    {
        UE_LOG(LogTemp, Log,
            TEXT("NavMeshSerializer: Saved [%s] (%d bytes)"),
            *FilePath, NavMeshData.Num());
        OnSaveComplete.Broadcast();
    }
    else
    {
        UE_LOG(LogTemp, Error,
            TEXT("NavMeshSerializer: Failed to write file [%s]"), *FilePath);
        OnOperationFailed.Broadcast();
    }
}

//----------------------------------------------------------------------//
// ロード・適用
//----------------------------------------------------------------------//

void ANavMeshSerializer::LoadAndApplyNavMesh(const FString& StageID, FVector StageOffset)
{
    const FString FilePath = GetNavDataFilePath(StageID);

    if (!FPaths::FileExists(FilePath))
    {
        UE_LOG(LogTemp, Error,
            TEXT("NavMeshSerializer: File not found [%s]"), *FilePath);
        OnOperationFailed.Broadcast();
        return;
    }

    TArray<uint8> NavMeshData;
    if (!FFileHelper::LoadFileToArray(NavMeshData, *FilePath))
    {
        UE_LOG(LogTemp, Error,
            TEXT("NavMeshSerializer: Failed to read file [%s]"), *FilePath);
        OnOperationFailed.Broadcast();
        return;
    }

    ARecastNavMesh* NavMesh = GetRecastNavMesh();
    if (!NavMesh)
    {
        OnOperationFailed.Broadcast();
        return;
    }

    DisableNavMeshAutoRebuild(NavMesh);

    // デシリアライズ（保存時の座標で復元される）
    FMemoryReader MemReader(NavMeshData, /*bIsPersistent=*/true);
    FObjectAndNameAsStringProxyArchive Reader(MemReader, /*bInLoadIfFindFails=*/true);
    NavMesh->Serialize(Reader);

    // ★オフセットが指定されている場合はNavMesh全体を移動
    if (!StageOffset.IsNearlyZero())
    {
        NavMesh->ApplyWorldOffset(StageOffset, /*bWorldShift=*/false);
        UE_LOG(LogTemp, Log,
            TEXT("NavMeshSerializer: Applied offset %s"),
            *StageOffset.ToString());
    }

    // ロード直後に再度ビルドキャンセル（保険）
    UNavigationSystemV1* NavSys =
        FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    if (NavSys)
    {
        // NavigationSystemにNavMeshを再登録
        NavSys->UnregisterNavData(NavMesh);
        NavSys->RequestRegistrationDeferred(*NavMesh);

        // 登録完了を1フレーム待ってからOnLoadCompleteを発火
        GetWorldTimerManager().SetTimer(
            RegistrationWaitHandle,
            this,
            &ANavMeshSerializer::OnNavDataRegistrationComplete,
            0.1f,   // 念のため0.1秒待つ
            false
        );
    }

    UE_LOG(LogTemp, Log,
        TEXT("NavMeshSerializer: Loaded [%s] (%d bytes)"),
        *FilePath, NavMeshData.Num());

    OnLoadComplete.Broadcast();
}

void ANavMeshSerializer::OnNavDataRegistrationComplete()
{
    UE_LOG(LogTemp, Log,
        TEXT("NavMeshSerializer: NavData registration complete."));
    OnLoadComplete.Broadcast();
}