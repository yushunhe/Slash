// Fill out your copyright notice in the Description page of Project Settings.


#include "Enemy/Enemy.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Components/AttributeComponent.h"
#include "Components/WidgetComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "Perception/PawnSensingComponent.h"
#include "HUD/HealthBarComponent.h"
#include "Items/Weapons/Weapon.h"
#include "Items/Weapons/RangedWeapon.h"
#include "AIController.h"
#include "DrawDebugHelpers.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet/GameplayStatics.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"

#include "Slash/Debug_macros.h"

// Sets default values
AEnemy::AEnemy()
{
	PrimaryActorTick.bCanEverTick = true;

	GetMesh()->SetCollisionObjectType(ECollisionChannel::ECC_WorldDynamic);
	GetMesh()->SetCollisionResponseToChannel(ECollisionChannel::ECC_Visibility, ECollisionResponse::ECR_Block);
	// 教程设置：敌人不挡摄像机，否则第三人称弹簧臂会在敌人靠近时被顶到角色脑袋里
	GetMesh()->SetCollisionResponseToChannel(ECollisionChannel::ECC_Camera, ECollisionResponse::ECR_Ignore);
	GetMesh()->SetGenerateOverlapEvents(true);

	HealthBarWidget = CreateDefaultSubobject<UHealthBarComponent>(TEXT("HealthBar"));
	HealthBarWidget->SetupAttachment(GetRootComponent());

	GetCharacterMovement()->bOrientRotationToMovement = true;
	bUseControllerRotationYaw = false;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;

	PawnSensing = CreateDefaultSubobject<UPawnSensingComponent>(TEXT("PawnSensing"));
	PawnSensing->SightRadius = 1000.f;
	PawnSensing->SetPeripheralVisionAngle(45.f);
}

void AEnemy::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (IsDead()) return;

	if (bIsBurstFiring)
	{
		FaceCombatTarget(DeltaTime);
	}

	if (EnemyState > EEnemyState::EES_Patrolling)
	{
		CheckCombatTarget();
	}
	else
	{
		CheckPatrolTarget();
	}
}

void AEnemy::BeginPlay()
{
	Super::BeginPlay();

	if (PawnSensing)
	{
		PawnSensing->OnSeePawn.AddDynamic(this, &AEnemy::PawnSeen);
	}
	InitializeEnemy();
	Tags.AddUnique(FName("Enemy"));
}

void AEnemy::InitializeEnemy()
{
	EnemyController = Cast<AAIController>(GetController());
	MoveToTarget(PatrolTarget);
	HideHealthBar();
	SpawnDefaultWeapon();
}

void AEnemy::SpawnDefaultWeapon()
{
	UWorld* World = GetWorld();
	if (World && WeaponClass)
	{
		AWeapon* DefaultWeapon = World->SpawnActor<AWeapon>(WeaponClass);
		if (DefaultWeapon)
		{
			DefaultWeapon->Equip(GetMesh(), WeaponSocketName, this, this);
			EquippedWeapon = DefaultWeapon;
		}
	}
}

void AEnemy::Die(const FName& SectionName)
{
	EnemyState = EEnemyState::EES_Dead;
	PlayMontageSection(DeathMontage, SectionName);
	ClearAttackTimer();
	StopBurst();
	ClearPatrolTimer();
	HideHealthBar();
	GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	GetCharacterMovement()->bOrientRotationToMovement = false;
	SetWeaponCollisionEnabled(ECollisionEnabled::NoCollision);
	SetLifeSpan(DeathLifeSpan);
}

bool AEnemy::InTargetRange(AActor* Target, double Radius)
{
	if (Target == nullptr)
		return false;

	const double DistanceToTarget = FVector::Dist2D(GetActorLocation(), Target->GetActorLocation());
	DRAW_SPHERE_SingleFrame(GetActorLocation());
	DRAW_SPHERE_SingleFrame(Target->GetActorLocation());
	return DistanceToTarget <= Radius;
}

void AEnemy::Attack()
{
	Super::Attack();
	if (CombatTarget == nullptr || !IsInsideAttackRadius() || IsDead()) return;

	EnemyState = EEnemyState::EES_Engaged;
	if (GetRangedWeapon())
	{
		StartBurst();
	}
	else
	{
		PlayAttackMontage();
	}
}

bool AEnemy::CanAttack()
{
	const bool bCanAttack =
		IsInsideAttackRadius() &&
		!IsAttacking() &&
		!IsEngaged() &&
		!IsDead();
	return bCanAttack;
}

void AEnemy::AttackEnd()
{
	EnemyState = EEnemyState::EES_NoState;
	CheckCombatTarget();
}

void AEnemy::StopAttackMontage()
{
	UAnimInstance* AnimInstance = GetMesh()->GetAnimInstance();
	if (AnimInstance && AttackMontage)
	{
		AnimInstance->Montage_Stop(0.25f, AttackMontage);
	}
}

void AEnemy::OnAttackMontageEnded(UAnimMontage* Montage, bool bInterrupted)
{
	// 被受击或 StopAttackMontage 打断时，由 GetHit_Implementation 负责重新评估状态
	if (bInterrupted) return;
	AttackEnd();
}

void AEnemy::PlayAttackMontage()
{
	UAnimInstance* AnimInstance = GetMesh()->GetAnimInstance();
	if (AnimInstance && AttackMontage)
	{
		AnimInstance->Montage_Play(AttackMontage);

		FOnMontageEnded EndDelegate;
		EndDelegate.BindUObject(this, &AEnemy::OnAttackMontageEnded);
		AnimInstance->Montage_SetEndDelegate(EndDelegate, AttackMontage);
		//const int32 Selection = FMath::RandRange(0, 1);
		FName SectionName = FName();
		switch (0)
		{
		case 0:
			SectionName = FName("Attack1");
			break;
		case 1:
			SectionName = FName("Attack2");
			break;
		default:
			break;
		}
		AnimInstance->Montage_JumpToSection(SectionName, AttackMontage);
	}
}

void AEnemy::MoveToTarget(AActor* Target)
{
	if (EnemyController == nullptr || Target == nullptr) return;

	FAIMoveRequest MoveRequest;
	MoveRequest.SetGoalActor(Target);
	MoveRequest.SetAcceptanceRadius(MoveAcceptanceRadius);
	EnemyController->MoveTo(MoveRequest);
}

AActor* AEnemy::ChoosePatrolTarget()
{
	TArray<AActor*> ValidTargets;
	for (AActor* Target : PatrolTargets)
	{
		if (Target && Target != PatrolTarget)
		{
			ValidTargets.AddUnique(Target);
		}
	}

	const int32 NumValidTargets = ValidTargets.Num();
	if (NumValidTargets > 0)
	{
		const int32 TargetSelection = FMath::RandRange(0, NumValidTargets - 1);
		return ValidTargets[TargetSelection];
	}
	return nullptr;
}

void AEnemy::PatrolTimerFinished()
{
	MoveToTarget(PatrolTarget);
}

void AEnemy::PawnSeen(APawn* SeenPawn)
{
	const bool bShouldChaseTarget =
		!IsDead() &&
		!IsChasing() &&
		EnemyState < EEnemyState::EES_Attacking &&
		SeenPawn->ActorHasTag(FName("SlashCharacter"));

	if (bShouldChaseTarget)
	{
		CombatTarget = SeenPawn;
		ClearPatrolTimer();
		ChaseTarget();
	}
}

void AEnemy::CheckPatrolTarget()
{
	if (PatrolTarget && EnemyController)
	{
		if (InTargetRange(PatrolTarget, PatrolRadius))
		{
			PatrolTarget = ChoosePatrolTarget();

			if (!GetWorldTimerManager().IsTimerActive(PatrolTimer))
			{
				const float WaitTime = FMath::RandRange(WaitMin, WaitMax);
				GetWorldTimerManager().SetTimer(PatrolTimer, this, &AEnemy::PatrolTimerFinished, WaitTime);
			}
		}
	}
}

void AEnemy::CheckCombatTarget()
{
	if (IsOutsideCombatRadius())
	{
		ClearAttackTimer();
		LoseInterest();
		if (!IsEngaged()) StartPatrolling();
	}
	else if (IsOutsideAttackRadius())
	{
		ClearAttackTimer();
		// 上一次 MoveTo 可能因导航尚未生成而失败，之后 IsChasing() 一直是真就再也不会重发，
		// 所以这里按间隔重试，直到真正走起来
		const bool bRetryDue =
			GetWorld() && (GetWorld()->GetTimeSeconds() - LastChaseAttemptTime) > ChaseRetryInterval;
		if (!IsEngaged() && !IsMovingToTarget() && bRetryDue)
		{
			ChaseTarget();
		}
	}
	else if (CanAttack())
	{
		StartAttackTimer();
	}
}

void AEnemy::HideHealthBar()
{
	if (HealthBarWidget)
	{
		HealthBarWidget->SetVisibility(false);
	}
}

void AEnemy::ShowHealthBar()
{
	if (HealthBarWidget)
	{
		HealthBarWidget->SetVisibility(true);
	}
}

void AEnemy::LoseInterest()
{
	CombatTarget = nullptr;
	HideHealthBar();
}

void AEnemy::StartPatrolling()
{
	EnemyState = EEnemyState::EES_Patrolling;
	GetCharacterMovement()->MaxWalkSpeed = PatrollingSpeed;
	MoveToTarget(PatrolTarget);
}

void AEnemy::ChaseTarget()
{
	EnemyState = EEnemyState::EES_Chasing;
	GetCharacterMovement()->MaxWalkSpeed = ChasingSpeed;
	LastChaseAttemptTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.f;
	MoveToTarget(CombatTarget);
}

bool AEnemy::IsMovingToTarget() const
{
	return EnemyController && EnemyController->GetMoveStatus() == EPathFollowingStatus::Moving;
}

bool AEnemy::IsOutsideCombatRadius()
{
	return !InTargetRange(CombatTarget, CombatRadius);
}

bool AEnemy::IsOutsideAttackRadius()
{
	return !InTargetRange(CombatTarget, GetEngageRadius());
}

bool AEnemy::IsInsideAttackRadius()
{
	return InTargetRange(CombatTarget, GetEngageRadius());
}

bool AEnemy::IsChasing()
{
	return EnemyState == EEnemyState::EES_Chasing;
}

bool AEnemy::IsAttacking()
{
	return EnemyState == EEnemyState::EES_Attacking;
}

bool AEnemy::IsDead()
{
	return EnemyState == EEnemyState::EES_Dead;
}

bool AEnemy::IsEngaged()
{
	return EnemyState == EEnemyState::EES_Engaged;
}

void AEnemy::ClearPatrolTimer()
{
	GetWorldTimerManager().ClearTimer(PatrolTimer);
}

void AEnemy::StartAttackTimer()
{
	EnemyState = EEnemyState::EES_Attacking;

	// 一进入攻击距离就停下，别继续往前走到贴脸
	if (EnemyController)
	{
		EnemyController->StopMovement();
	}

	const float AttackTime = FMath::RandRange(AttackMin, AttackMax);
	if (AttackTime <= 0.f)
	{
		// 没有出手前摇：立刻攻击
		Attack();
		return;
	}

	GetWorldTimerManager().SetTimer(AttackTimer, this, &AEnemy::Attack, AttackTime);
}

void AEnemy::ClearAttackTimer()
{
	GetWorldTimerManager().ClearTimer(AttackTimer);
}

ARangedWeapon* AEnemy::GetRangedWeapon() const
{
	return Cast<ARangedWeapon>(EquippedWeapon);
}

double AEnemy::GetEngageRadius() const
{
	return GetRangedWeapon() ? ShootRadius : AttackRadius;
}

void AEnemy::StartBurst()
{
	BurstShotsFired = 0;
	bIsBurstFiring = true;
	GetCharacterMovement()->bOrientRotationToMovement = false;

	// 连发一开始就切到开火姿势，第一枪和动作同步
	PlayRifleFireAnimation();

	// 先设计时器再开第一枪：若第一枪就结束或换弹，计时器会被改写/清掉
	GetWorldTimerManager().SetTimer(BurstTimer, this, &AEnemy::FireBurstShot, BurstFireInterval, true);
	FireBurstShot();
}

void AEnemy::FireBurstShot()
{
	if (IsDead())
	{
		StopBurst();
		return;
	}

	ARangedWeapon* Rifle = GetRangedWeapon();
	if (Rifle == nullptr || CombatTarget == nullptr)
	{
		FinishBurst();
		return;
	}

	if (Rifle->GetAmmoInMagazine() <= 0)
	{
		// 弹匣打空：保持 Engaged 换弹，换弹完成后回到 AttackEnd 重新评估
		StopBurst();
		Rifle->Reload();
		GetWorldTimerManager().SetTimer(BurstTimer, this, &AEnemy::AttackEnd, Rifle->GetReloadTime(), false);
		return;
	}

	Rifle->FireAt(CombatTarget->GetActorLocation() + AimOffset);

	if (++BurstShotsFired >= BurstCount)
	{
		FinishBurst();
	}
}

void AEnemy::FinishBurst()
{
	// 用计时器延后 AttackEnd，避免同一帧内同步重入 Attack -> StartBurst
	StopBurst();
	GetWorldTimerManager().SetTimer(BurstTimer, this, &AEnemy::AttackEnd, BurstFireInterval, false);
}

void AEnemy::StopBurst()
{
	bIsBurstFiring = false;
	GetWorldTimerManager().ClearTimer(BurstTimer);
	StopRifleFireAnimation();
	if (!IsDead())
	{
		GetCharacterMovement()->bOrientRotationToMovement = true;
	}
}

void AEnemy::PlayRifleFireAnimation()
{
	if (bRifleFirePlaying || RifleFireAnimation == nullptr)
	{
		return;
	}

	USkeletalMeshComponent* MeshComp = GetMesh();
	UAnimInstance* AnimInstance = MeshComp ? MeshComp->GetAnimInstance() : nullptr;
	if (AnimInstance == nullptr)
	{
		return;
	}

	// 连发期间循环播放；和玩家的开火动作一样走插槽，保留状态机里的移动/死亡姿态
	constexpr int32 LoopCount = 100000;
	RifleFireMontageInstance = AnimInstance->PlaySlotAnimationAsDynamicMontage(
		RifleFireAnimation,
		RifleFireSlotName,
		0.1f,
		0.15f,
		1.f,
		LoopCount,
		0.f,
		0.f);

	bRifleFirePlaying = RifleFireMontageInstance != nullptr;
}

void AEnemy::StopRifleFireAnimation()
{
	if (!bRifleFirePlaying)
	{
		return;
	}

	if (USkeletalMeshComponent* MeshComp = GetMesh())
	{
		if (UAnimInstance* AnimInstance = MeshComp->GetAnimInstance())
		{
			AnimInstance->Montage_Stop(0.2f, RifleFireMontageInstance);
		}
	}

	RifleFireMontageInstance = nullptr;
	bRifleFirePlaying = false;
}

void AEnemy::FaceCombatTarget(float DeltaTime)
{
	if (CombatTarget == nullptr) return;

	FVector ToTarget = CombatTarget->GetActorLocation() - GetActorLocation();
	ToTarget.Z = 0.f;
	if (ToTarget.IsNearlyZero()) return;

	const FRotator Current = GetActorRotation();
	const FRotator Desired(0.f, ToTarget.Rotation().Yaw, 0.f);
	SetActorRotation(FMath::RInterpTo(Current, Desired, DeltaTime, 10.f));
}

void AEnemy::GetHit_Implementation(const FVector& ImpactPoint)
{
	//DRAW_SPHERE_COLOR(ImpactPoint, FColor::Cyan);
	ClearAttackTimer();
	StopBurst();
	SetWeaponCollisionEnabled(ECollisionEnabled::NoCollision);
	StopAttackMontage();

	if (Attributes && Attributes->IsAlive())
	{
		DirectionalHitReact(ImpactPoint);
	}
	else
	{
		DirectionalDie(ImpactPoint);
	}

	// 受击会打断攻击蒙太奇，AttackEnd 不会再触发，所以这里主动重新评估状态
	if (!IsDead())
	{
		EnemyState = EEnemyState::EES_NoState;
		CheckCombatTarget();
		ShowHealthBar();
	}

	if (HitSound)
	{
		UGameplayStatics::PlaySoundAtLocation(this, HitSound, ImpactPoint);
	}

	if (HitParticles)
	{
		UGameplayStatics::SpawnEmitterAtLocation(GetWorld(), HitParticles, ImpactPoint);
	}
}

void AEnemy::DirectionalDie(const FVector& ImpactPoint)
{
	const FVector Forward = GetActorForwardVector();
	const FVector ImpactLowered(ImpactPoint.X, ImpactPoint.Y, GetActorLocation().Z);
	const FVector ToHit = (ImpactLowered - GetActorLocation()).GetSafeNormal();

	const double CosTheta = FVector::DotProduct(Forward, ToHit);
	double Theta = FMath::Acos(CosTheta);
	//convert to degrees
	Theta = FMath::RadiansToDegrees(Theta);

	const FVector CrossProduct = FVector::CrossProduct(Forward, ToHit);
	if (CrossProduct.Z < 0.f)
	{
		Theta *= -1.f;
	}

	FName Section("DeathBack");
	DeathPose = EDeathPose::EDP_DeadBack;
	if (Theta >= -45.f && Theta < 45.f)
	{
		Section = FName("DeathFront");
		DeathPose = EDeathPose::EDP_DeadFront;
	}
	else if (Theta >= -135.f && Theta < -45.f)
	{
		Section = FName("DeathLeft");
		DeathPose = EDeathPose::EDP_DeadLeft;
	}
	else if (Theta >= 45.f && Theta < 135.f)
	{
		Section = FName("DeathBack");
		DeathPose = EDeathPose::EDP_DeadBack;
	}
	Die(Section);
}

void AEnemy::HandleDamage(float DamageAmount)
{
	Super::HandleDamage(DamageAmount);

	if (Attributes && HealthBarWidget)
	{
		HealthBarWidget->SetHealthPercent(Attributes->GetHealthPercent());
	}
}

float AEnemy::TakeDamage(float DamageAmount, FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
	if (Attributes && HealthBarWidget)
	{
		Attributes->ReceiveDamage(DamageAmount);
		HealthBarWidget->SetHealthPercent(Attributes->GetHealthPercent());
	}
	CombatTarget = EventInstigator ? EventInstigator->GetPawn() : nullptr;
	if (CombatTarget)
	{
		ChaseTarget();
	}
	return DamageAmount;
}

void AEnemy::Destroyed()
{
	if (EquippedWeapon)
	{
		EquippedWeapon->Destroy();
	}
}
