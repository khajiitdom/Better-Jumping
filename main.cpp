#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <REL/Relocation.h>
#include <xbyak/xbyak.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <memory>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <type_traits>
namespace logger = SKSE::log;
namespace Plugin {
inline constexpr auto NAME = "BetterJumpingSE";
inline constexpr REL::Version VERSION{1, 9, 6, 0};
}

int   overwriteJump = 0;
bool  doJump = false;
bool  isSprint = false;
int   cfg_jumpCount = 0;
int   cfg_perk = 0;
float cfg_limitFallTime = 0.0f;
bool   cfg_sprintJump = false;
float cfg_normalMult = 1.0f;
float cfg_secondMult = 1.0f;
float cfg_sprintMult = 1.0f;
bool   cfg_enableMomentum = false;
bool cfg_blockForceLand = false;
float cfg_coyoteTime = 0.0f;

template <typename T>
bool TryParse(const std::string& s, T& value)
{
	if (s.empty())
		return false;

	char* endVal = nullptr;

	if constexpr (std::is_same_v<T, int>) {
		long ret = std::strtol(s.c_str(), &endVal, 0);
		if (endVal == s.c_str() || *endVal != '\0')
			return false;
		value = static_cast<int>(ret);
		return true;
	} else if constexpr (std::is_same_v<T, float>) {
		float ret = std::strtof(s.c_str(), &endVal);
		if (endVal == s.c_str() || *endVal != '\0')
			return false;
		value = ret;
		return true;
	}
	return false;
}

void LoadJumpCount()
{
	const std::string filePath = "Data\\SKSE\\Plugins\\BetterJumpingSE.txt";
	std::ifstream     file(filePath);

	if (!file.is_open()) {
		auto absolutePath = std::filesystem::absolute(filePath).string();

		SKSE::log::warn("Could not open config file: {}", absolutePath);
		return;
	}

	std::string line;
	int         index = 0;
	while (std::getline(file, line)) {
		std::string sv = line;
		while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) {
			sv.pop_back();
		}

		if (sv.empty() || sv[0] == ';') {
			continue;
		}

		switch (index) {
		case 0:
			{
				int ret;
				if (TryParse(sv, ret)) {
					if (ret < 0)
						cfg_jumpCount = -1;
					else if (ret <= 1)
						cfg_jumpCount = 0;
					else
						cfg_jumpCount = ret - 1;
				}
				break;
			}
		case 1:
			{
				int ret;
				if (TryParse(sv, ret)) {
					cfg_perk = ret;
				}
				break;
			}
		case 2:
			{
				float ret;
				if (TryParse(sv, ret) && ret >= 0.0f) {
					cfg_limitFallTime = ret;
				}
				break;
			}
		case 3:
			{
				int ret;
				if (TryParse(sv, ret)) {
					cfg_sprintJump = ret != 0;
				}
				break;
			}
		case 4:
			{
				float ret;
				if (TryParse(sv, ret) && ret > 0.0f) {
					cfg_normalMult = ret;
				}
				break;
			}
		case 5:
			{
				float ret;
				if (TryParse(sv, ret) && ret > 0.0f) {
					cfg_secondMult = ret;
				}
				break;
			}
		case 6:
			{
				float ret;
				if (TryParse(sv, ret) && ret > 0.0f) {
					cfg_sprintMult = ret;
				}
				break;
			}
		case 7:
			{
				int ret;
				if (TryParse(sv, ret)) {
					cfg_enableMomentum = ret != 0;
				}
				break;
			}
		case 8:
			{
				float ret;
				if (TryParse(sv, ret) && ret >= 0.0f) {
					cfg_coyoteTime = ret;
				}
				break;
			}
		case 9:
			{
				int ret;
				if (TryParse(sv, ret))
					cfg_blockForceLand = ret != 0;
				break;
			}
		default:
			break;
		}
		index++;
	}

	int jumpCount = cfg_jumpCount == -1 ? cfg_jumpCount : cfg_jumpCount + 1;

	logger::info("BetterJumpingSE Config: JumpCount={}, Perk={:#x}, FallTime={:g}, SprintJump={}, NormalMult={:g}, SecondMult={:g}, SprintMult={:g}, Momentum={}, CoyoteTime={:g}",
		jumpCount, cfg_perk, cfg_limitFallTime, cfg_sprintJump, cfg_normalMult, cfg_secondMult, cfg_sprintMult, cfg_enableMomentum, cfg_coyoteTime);
}

float MultiplyJump(RE::Actor* actor)
{
	float scale = actor->GetScale();
	scale *= cfg_normalMult;
	if (doJump)
		scale *= cfg_secondMult;
	if (isSprint)
		scale *= cfg_sprintMult;
	return scale;
}

bool PerkCheck(RE::Actor* actor)
{
	if (cfg_perk == 0)
		return true;

	auto perk = RE::TESForm::LookupByID<RE::BGSPerk>(cfg_perk);
	if (perk == nullptr)
		return false;

	return actor->HasPerk(perk);
}

bool CanSecondJump()
{
	auto player = RE::PlayerCharacter::GetSingleton();
	if (!player)
		return false;

	auto charController = player->GetCharController();
	if (!charController)
		return false;

	doJump = false;

	bool iSyncSprintState = false;
	player->GetGraphVariableBool("iSyncSprintState", iSyncSprintState);
	isSprint = iSyncSprintState || player->AsActorState()->IsSprinting();

	if (isSprint && !cfg_sprintJump)
		return false;

	RE::hkVector4 velocity;
	charController->GetLinearVelocityImpl(velocity);
	float verticalVelocity = velocity.quad.m128_f32[2];

	if (charController->flags.all(RE::CHARACTER_FLAGS::kCanJump)) {
		overwriteJump = PerkCheck(player) ? cfg_jumpCount : 0;
	} else if (verticalVelocity <= 0.0f && charController->fallTime < cfg_coyoteTime) {
		doJump = true;
	} else if (overwriteJump != 0) {
		if (cfg_limitFallTime > 0 && charController->fallTime >= cfg_limitFallTime)
			return false;
		if (overwriteJump > 0)
			--overwriteJump;
		doJump = true;
	} else if (!player->IsOnMount()) {
		return false;
	}

	return true;
}

RE::hkpCharacterStateType CanSecondJump2(RE::bhkCharacterController* charController)
{
	auto state = charController->context.currentState;
	auto playerForLog = RE::PlayerCharacter::GetSingleton();
	if (playerForLog && playerForLog->GetCharController() == charController) {
		static const RE::bhkCharacterController* lastController = nullptr;
		static int lastState = -1;
		const int current = static_cast<int>(state);
		if (lastController != charController || lastState != current) {
			logger::info("Jump state: {} -> {}, fallTime={}, pending={}", lastState, current, charController->fallTime, doJump);
			lastController = charController;
			lastState = current;
		}
		if (state == RE::hkpCharacterStateType::kOnGround)
			doJump = false;
	}

	if (state != RE::hkpCharacterStateType::kInAir)
		return state;

	if (!doJump)
		return state;

	auto player = RE::PlayerCharacter::GetSingleton();
	if (!player || player->GetCharController() != charController)
		return state;

	if (cfg_limitFallTime > 0 && charController->fallTime >= cfg_limitFallTime) {
		doJump = false;
		return state;
	}

	doJump = false;
	return RE::hkpCharacterStateType::kJumping;
}

using namespace RE::Movement;

TypeData MergeMaxMovementTypeData(const TypeData& a, const TypeData& b, const RE::BSFixedString& newName)
{
	TypeData result = a;
	result.typeName = newName;

	for (uint32_t dir = 0; dir < SPEED_DIRECTIONS::kTotal; ++dir) {
		for (uint32_t speedIdx = 0; speedIdx < MaxSpeeds::kTotal; ++speedIdx) {
			result.defaultData.speeds[dir][speedIdx] = (std::max)(
				a.defaultData.speeds[dir][speedIdx],
				b.defaultData.speeds[dir][speedIdx]);
		}
	}

	result.defaultData.rotateWhileMovingRun = (std::max)(a.defaultData.rotateWhileMovingRun, b.defaultData.rotateWhileMovingRun);
	result.directional = (std::max)(a.directional, b.directional);
	result.movementSpeed = (std::max)(a.movementSpeed, b.movementSpeed);
	result.rotationSpeed = (std::max)(a.rotationSpeed, b.rotationSpeed);

	return result;
}

bool                                                   ApplyMomentum(RE::Actor* actor, RE::BGSMovementType* type, TypeData* typeData);
static inline REL::Relocation<decltype(ApplyMomentum)> originalMovementFunction;
static const RE::BSFixedString                         kOverrideName = "BetterJumpingOverride";

TypeData tempTypeData;
bool sprintSnapshotValid = false;
bool sprintMomentumActive = false;
bool wasInAir = false;
const RE::bhkCharacterController* momentumController = nullptr;

bool ApplyMomentum(RE::Actor* actor, RE::BGSMovementType* type, TypeData* typeData)
{
	auto result = originalMovementFunction(actor, type, typeData);

	if (!actor->IsPlayerRef())
		return result;

	auto charController = actor->GetCharController();

	if (!charController) {
		momentumController = nullptr;
		sprintSnapshotValid = false;
		sprintMomentumActive = false;
		wasInAir = false;
		return result;
	}

	// Preserve a pre-jump movement profile, not the transient sprint flag.
	if (!type || !typeData)
		return result;

	if (momentumController != charController) {
		momentumController = charController;
		sprintSnapshotValid = false;
		sprintMomentumActive = false;
		wasInAir = false;
	}

	const auto state = charController->context.currentState;
	const bool inAir = state == RE::hkpCharacterStateType::kJumping ||
	                   state == RE::hkpCharacterStateType::kInAir;
	bool graphSprint = false;
	actor->GetGraphVariableBool("iSyncSprintState", graphSprint);
	const bool sprinting = actor->AsActorState()->IsSprinting() || graphSprint;

	if (inAir) {
		if (!wasInAir) {
			sprintMomentumActive = sprintSnapshotValid;
			logger::info("Momentum takeoff: snapshot={}, active={}", sprintSnapshotValid, sprintMomentumActive);
		}
		if (sprintMomentumActive) {
			*typeData = MergeMaxMovementTypeData(*typeData, tempTypeData, kOverrideName);
		}
	} else {
		if (wasInAir)
			logger::info("Momentum landing: clearing airborne override");
		sprintMomentumActive = false;
		sprintSnapshotValid = false;
		if (result && state == RE::hkpCharacterStateType::kOnGround && sprinting &&
		    typeData->typeName != kOverrideName) {
			tempTypeData = *typeData;
			sprintSnapshotValid = true;
		}
	}
	wasInAir = inAir;
	return result;
}

void Hooks_JumpState_Commit()
{
	auto targetOffset = REL::VariantID(76436, 78275, 0xE145B0).address() + REL::Relocate(0xCBB, 0xBA3, 0xCBB);

	std::uint8_t patch[] = { 0x48, 0x89, 0xF1 };
	REL::safe_write(targetOffset - sizeof(patch), patch, sizeof(patch));

	auto& trampoline = SKSE::GetTrampoline();
	trampoline.write_call<5>(targetOffset, CanSecondJump2);
}

void Hooks_JumpJump_Commit()
{
	struct Code : Xbyak::CodeGenerator
	{
		Code(std::uintptr_t target)
		{
			Xbyak::Label SJCodeDoAnyway;
			mov(rax, (uintptr_t)CanSecondJump);
			call(rax);
			test(al, al);
			jnz(SJCodeDoAnyway);

			jmp(ptr[rip]);
			dq(target + REL::Relocate(0x67, 0x67, 0x62));

			L(SJCodeDoAnyway);
			jmp(ptr[rip]);
			dq(target + REL::Relocate(0x56, 0x56, 0x56));
			
		}
	};

	auto target = REL::VariantID(41349, 42423, 0x7310B0).address() + REL::Relocate(0xB2, 0xB0, 0x94);

	Code code(target);
	code.ready();

	auto& trampoline = SKSE::GetTrampoline();
	trampoline.write_branch<6>(target, trampoline.allocate(code));
}

static void Install()
{
	logger::info("Installing");

	LoadJumpCount();

	Hooks_JumpState_Commit();
	Hooks_JumpJump_Commit();

	auto& trampoline = SKSE::GetTrampoline();

	auto blockforceLand = REL::VariantID(78200, 80098, 0xE725C0).address() + REL::Relocate(0x6A, 0x6C, 0x6A);
	if (cfg_blockForceLand) {
		REL::safe_write(blockforceLand, static_cast<std::uint8_t>(0xEB));
		logger::info("ForceLand: legacy suppression enabled");
	} else {
		logger::info("ForceLand: native landing branch preserved (experimental)");
	}

	auto jumpMult = REL::VariantID(36271, 37257, 0x5DA540).address() + REL::Relocate(0x190, 0x17F, 0x190);
	trampoline.write_call<5>(jumpMult, MultiplyJump);

	if (cfg_enableMomentum) {
		auto movementType = REL::VariantID(36919, 37944, 0x610C60).address() + REL::Relocate(0xA1, 0x146, 0x16F);
		originalMovementFunction = trampoline.write_call<5>(movementType, ApplyMomentum);
	}

	logger::info("Install Success");
}



SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	if (auto path = SKSE::log::log_directory()) {
		*path /= "BetterJumpingSE.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		spdlog::set_default_logger(std::make_shared<spdlog::logger>("BetterJumpingSE", sink));
		spdlog::set_level(spdlog::level::info);
		spdlog::flush_on(spdlog::level::info);
	}

	SKSE::AllocTrampoline(1 << 7);

	const auto runtimeVer = REL::Module::get().version();

	std::string_view runtime;
	switch (REL::Module::GetRuntime()) {
	case REL::Module::Runtime::SE:
		runtime = "SE";
		break;
	case REL::Module::Runtime::AE:
		runtime = "AE";
		break;
	case REL::Module::Runtime::VR:
		runtime = "VR";
		break;
	}

	logger::info("Skyrim {} v{}.{}.{}", runtime, runtimeVer[0], runtimeVer[1], runtimeVer[2]);
	logger::info("{} v{}.{}.{}", Plugin::NAME, Plugin::VERSION[0], Plugin::VERSION[1], Plugin::VERSION[2]);

	Install();

	return true;
}
