#ifndef GAME_CLIENT_AI_AVOID_H
#define GAME_CLIENT_AI_AVOID_H

#include <algorithm>
#include <cmath>
#include <vector>
#include <base/vmath.h>
#include <generated/protocol.h>
#include <game/collision.h>
#include <game/gamecore.h>
#include <game/mapitems.h>

#if defined(CONF_PLATFORM_IOS)

extern "C" int IosAiGetFlag(int Flag);
extern "C" int IosAiGetInt(int Index);

inline bool AiIsFreezeTile(int T)
{
	return T == TILE_FREEZE || T == TILE_DFREEZE || T == TILE_LFREEZE || T == TILE_DEATH;
}

inline bool AiIsFreezeAt(const CCollision *pCol, vec2 Pos)
{
	const int Index = pCol->GetPureMapIndex(Pos.x, Pos.y);
	const int Tile = pCol->GetTileIndex(Index);
	const int Front = pCol->GetFrontTileIndex(Index);
	return AiIsFreezeTile(Tile) || AiIsFreezeTile(Front);
}

// Checks the tee hitbox (28x28) around its center for freeze tiles.
// The samples are 7 px apart, so any freeze tile that overlaps the hitbox
// touches at least one sample.
inline bool AiTouchesFreeze(const CCollision *pCol, vec2 Pos)
{
	for(int iy = -2; iy <= 2; iy++)
	{
		for(int ix = -2; ix <= 2; ix++)
		{
			if(AiIsFreezeAt(pCol, Pos + vec2(ix * 7.0f, iy * 7.0f)))
				return true;
		}
	}
	return false;
}

// True when there is any freeze tile near the tee (or below it, when falling),
// so the simulation is skipped when it cannot matter.
inline bool AiNearFreeze(const CCollision *pCol, vec2 Pos)
{
	for(int dy = -4; dy <= 12; dy++)
	{
		for(int dx = -4; dx <= 4; dx++)
		{
			if(AiIsFreezeAt(pCol, Pos + vec2(dx * 16.0f, dy * 16.0f)))
				return true;
		}
	}
	return false;
}

struct CAiLaser
{
	vec2 m_From;
	vec2 m_To;
	vec2 m_Vel;
};

inline std::vector<CAiLaser> &AiLaserList()
{
	static std::vector<CAiLaser> s_aLasers;
	return s_aLasers;
}

inline float AiPointSegmentDist(vec2 P, vec2 A, vec2 B)
{
	const vec2 AB = B - A;
	const float Len2 = dot(AB, AB);
	float T = Len2 > 0.0001f ? dot(P - A, AB) / Len2 : 0.0f;
	if(T < 0.0f)
		T = 0.0f;
	else if(T > 1.0f)
		T = 1.0f;
	return distance(P, A + AB * T);
}

struct CAiPlayer
{
	vec2 m_Pos;
	vec2 m_Vel;
	bool m_Frozen;
	bool m_HookedMe; // this player's hook holds the local tee
	int m_HookedId; // client id held by this player's hook, -1 if none
	int m_HookState;
	vec2 m_HookPos;
	char m_aName[24];
};

inline std::vector<CAiPlayer> &AiPlayerList()
{
	static std::vector<CAiPlayer> s_aPlayers;
	return s_aPlayers;
}

inline float AiPlayerCost(vec2 Pos, int Tick)
{
	float Cost = 0.0f;
	for(const CAiPlayer &P : AiPlayerList())
	{
		const vec2 At = P.m_Pos + P.m_Vel * (float)Tick;
		const float Dist = distance(Pos, At);
		if(Dist < 34.0f)
			Cost += (34.0f - Dist) * 6.0f;
	}
	return Cost;
}

inline bool AiNearPlayer(vec2 Pos, float Radius)
{
	for(const CAiPlayer &P : AiPlayerList())
	{
		if(distance(Pos, P.m_Pos) < Radius)
			return true;
	}
	return false;
}

struct CAiProjectile
{
	vec2 m_Pos;
	vec2 m_Vel;
};

inline std::vector<CAiProjectile> &AiProjectileList()
{
	static std::vector<CAiProjectile> s_aProjectiles;
	return s_aProjectiles;
}

inline float AiProjectileCost(vec2 Pos, int Tick)
{
	float Cost = 0.0f;
	for(const CAiProjectile &P : AiProjectileList())
	{
		const vec2 At = P.m_Pos + P.m_Vel * (float)Tick;
		const float Dist = distance(Pos, At);
		if(Dist < 24.0f)
			Cost += 5000.0f;
		else if(Dist < 46.0f)
			Cost += (46.0f - Dist) * 40.0f;
	}
	return Cost;
}

inline bool AiNearProjectile(vec2 Pos, float Radius, int Tick = 0)
{
	for(const CAiProjectile &P : AiProjectileList())
	{
		const vec2 At = P.m_Pos + P.m_Vel * (float)Tick;
		if(distance(Pos, At) < Radius)
			return true;
	}
	return false;
}

inline bool AiNearLaser(vec2 Pos, float Radius = 20.0f, int Tick = 0)
{
	for(const CAiLaser &L : AiLaserList())
	{
		const vec2 From = L.m_From + L.m_Vel * (float)Tick;
		const vec2 To = L.m_To + L.m_Vel * (float)Tick;
		if(AiPointSegmentDist(Pos, From, To) < Radius)
			return true;
	}
	return false;
}

// Real danger right now: freeze under the hitbox, a laser through it, or a projectile close.
// Mere closeness to freeze tiles is not danger, so one tile wide corridors stay calm.
inline bool AiInDanger(const CCollision *pCol, vec2 Pos, int Tick, bool bProjectiles, bool bLasers)
{
	if(AiTouchesFreeze(pCol, Pos))
		return true;
	if(bLasers && AiNearLaser(Pos, 20.0f, Tick))
		return true;
	if(bProjectiles && AiNearProjectile(Pos, 22.0f, Tick))
		return true;
	return false;
}

struct CAiAvoidSim
{
	vec2 m_Pos;
	vec2 m_Vel;
	bool m_Grounded;
	bool m_JumpHeld;
	// Same values as CCharacterCore (HOOK_IDLE, HOOK_FLYING, HOOK_GRABBED, HOOK_RETRACT_*, HOOK_RETRACTED).
	int m_HookState;
	vec2 m_HookPos;
	vec2 m_HookDir;
	vec2 m_HookTeleBase;
	bool m_NewHook;
	int m_HookTick;
	int m_Tick;
};

inline void AiAvoidStep(const CCollision *pCol, CAiAvoidSim *pSim, int Dir, bool Jump, bool Hook = false, vec2 Aim = vec2(0.0f, 0.0f))
{
	// Same tuning as src/game/tuning.h with SERVER_TICK_SPEED = 50.
	const bool Grounded = pCol->IsOnGround(pSim->m_Pos, 28.0f);
	pSim->m_Vel.y += 0.5f;
	// handle hook input like CCharacterCore::Tick
	if(Hook)
	{
		if(pSim->m_HookState == HOOK_IDLE)
		{
			pSim->m_HookState = HOOK_FLYING;
			pSim->m_HookPos = pSim->m_Pos + Aim * 42.0f;
			pSim->m_HookDir = Aim;
			pSim->m_HookTick = 0;
			pSim->m_NewHook = false;
		}
	}
	else
	{
		pSim->m_HookState = HOOK_IDLE;
		pSim->m_HookPos = pSim->m_Pos;
	}
	const float MaxSpeed = Grounded ? 10.0f : (250.0f / 50.0f);
	const float Accel = Grounded ? (100.0f / 50.0f) : 1.5f;
	const float Friction = Grounded ? 0.5f : 0.95f;
	if(Jump && !pSim->m_JumpHeld && Grounded)
		pSim->m_Vel.y -= 13.2f;
	pSim->m_JumpHeld = Jump;
	if(Dir < 0)
	{
		pSim->m_Vel.x -= Accel;
		if(pSim->m_Vel.x < -MaxSpeed)
			pSim->m_Vel.x = -MaxSpeed;
	}
	else if(Dir > 0)
	{
		pSim->m_Vel.x += Accel;
		if(pSim->m_Vel.x > MaxSpeed)
			pSim->m_Vel.x = MaxSpeed;
	}
	else
	{
		pSim->m_Vel.x *= Friction;
	}
	// do hook, same order and numbers as CCharacterCore::Tick
	if(pSim->m_HookState == HOOK_IDLE)
	{
		pSim->m_HookPos = pSim->m_Pos;
	}
	else if(pSim->m_HookState >= HOOK_RETRACT_START && pSim->m_HookState < HOOK_RETRACT_END)
	{
		pSim->m_HookState++;
	}
	else if(pSim->m_HookState == HOOK_RETRACT_END)
	{
		pSim->m_HookState = HOOK_RETRACTED;
	}
	else if(pSim->m_HookState == HOOK_FLYING)
	{
		const vec2 HookBase = pSim->m_NewHook ? pSim->m_HookTeleBase : pSim->m_Pos;
		vec2 NewPos = pSim->m_HookPos + pSim->m_HookDir * 80.0f;
		if(distance(HookBase, NewPos) > 380.0f)
		{
			pSim->m_HookState = HOOK_RETRACT_START;
			NewPos = HookBase + normalize(NewPos - HookBase) * 380.0f;
		}
		bool GoingToHitGround = false;
		bool GoingToRetract = false;
		bool GoingThroughTele = false;
		int TeleNr = 0;
		const int Hit = pCol->IntersectLineTeleHook(pSim->m_HookPos, NewPos, &NewPos, nullptr, &TeleNr);
		if(Hit)
		{
			if(Hit == TILE_NOHOOK)
				GoingToRetract = true;
			else if(Hit == TILE_TELEINHOOK)
				GoingThroughTele = true;
			else
				GoingToHitGround = true;
		}
		if(pSim->m_HookState == HOOK_FLYING)
		{
			if(GoingToHitGround)
				pSim->m_HookState = HOOK_GRABBED;
			else if(GoingToRetract)
				pSim->m_HookState = HOOK_RETRACT_START;
			if(GoingThroughTele && TeleNr > 0 && !pCol->TeleOuts(TeleNr - 1).empty())
			{
				pSim->m_HookPos = pCol->TeleOuts(TeleNr - 1)[0] + Aim * 42.0f;
				pSim->m_HookDir = Aim;
				pSim->m_HookTeleBase = pSim->m_HookPos;
				pSim->m_NewHook = true;
			}
			else
			{
				pSim->m_HookPos = NewPos;
			}
		}
	}
	if(pSim->m_HookState == HOOK_GRABBED)
	{
		// A hook on a tile never expires by itself, only on release.
		if(distance(pSim->m_HookPos, pSim->m_Pos) > 46.0f)
		{
			vec2 HookVel = normalize(pSim->m_HookPos - pSim->m_Pos) * 3.0f;
			if(HookVel.y > 0)
				HookVel.y *= 0.3f;
			if((HookVel.x < 0 && Dir < 0) || (HookVel.x > 0 && Dir > 0))
				HookVel.x *= 0.95f;
			else
				HookVel.x *= 0.75f;
			const vec2 NewVel = pSim->m_Vel + HookVel;
			const float NewVelLength = length(NewVel);
			if(NewVelLength < 15.0f || NewVelLength < length(pSim->m_Vel))
				pSim->m_Vel = NewVel;
		}
	}
	bool bNewGrounded = false;
	pCol->MoveBox(&pSim->m_Pos, &pSim->m_Vel, vec2(28.0f, 28.0f), vec2(0.0f, 0.0f), &bNewGrounded);
	pSim->m_Grounded = bNewGrounded;
	pSim->m_Tick++;
}

inline float AiDangerCost(const CCollision *pCol, vec2 Pos, int Tick = 0, bool bProjectiles = true, bool bLasers = true)
{
	float Cost = 0.0f;
	if(AiTouchesFreeze(pCol, Pos))
		Cost += 1000000.0f;
	static const vec2 s_aProbe[] = {
		vec2(28.0f, 0.0f), vec2(-28.0f, 0.0f), vec2(0.0f, 28.0f), vec2(0.0f, -28.0f),
		vec2(20.0f, 20.0f), vec2(-20.0f, 20.0f), vec2(20.0f, -20.0f), vec2(-20.0f, -20.0f),
	};
	for(const vec2 &Off : s_aProbe)
	{
		if(AiIsFreezeAt(pCol, Pos + Off))
			Cost += 30.0f;
	}
	if(bLasers)
	{
		for(const CAiLaser &L : AiLaserList())
		{
			const float Dist = AiPointSegmentDist(Pos, L.m_From + L.m_Vel * (float)Tick, L.m_To + L.m_Vel * (float)Tick);
			if(Dist < 26.0f)
				Cost += 4000.0f;
			else if(Dist < 52.0f)
				Cost += (52.0f - Dist) * 40.0f;
		}
	}
	Cost += AiPlayerCost(Pos, Tick);
	if(bProjectiles)
		Cost += AiProjectileCost(Pos, Tick);
	return Cost;
}

inline bool AiAtFreezeEdge(const CCollision *pCol, vec2 Pos, int Tick = 0, bool bLasers = true)
{
	if(bLasers && AiNearLaser(Pos, 22.0f, Tick))
		return true;
	if(AiTouchesFreeze(pCol, Pos))
		return true;
	static const vec2 s_aEdge[] = {
		vec2(-17.0f, 0.0f), vec2(17.0f, 0.0f), vec2(0.0f, -17.0f), vec2(0.0f, 17.0f),
		vec2(-13.0f, -13.0f), vec2(13.0f, -13.0f), vec2(-13.0f, 13.0f), vec2(13.0f, 13.0f),
	};
	for(const vec2 &Off : s_aEdge)
	{
		if(AiIsFreezeAt(pCol, Pos + Off))
			return true;
	}
	return false;
}

struct CAiPlanNode
{
	CAiAvoidSim m_Sim;
	int m_FirstDir;
	int m_FirstJump;
	int m_FirstHook;
	vec2 m_FirstAim;
	long long m_Cost;
	int m_Dev;
};

inline long long AiPlanScore(const CAiPlanNode &N)
{
	return N.m_Cost * 64 + N.m_Dev;
}

inline bool AiPlanBetter(const CAiPlanNode &A, const CAiPlanNode &B)
{
	return AiPlanScore(A) < AiPlanScore(B);
}

// Runs beam search over direction, jump and hook inputs.
// bAllowHook: try firing the hook in 32 directions on the first tick.
inline bool AiSearchPlan(const CCollision *pCol, const CAiAvoidSim &BaseSim, int UserDir, bool UserJump, vec2 UserAim, bool bAllowHook, bool bProjectiles, bool bLasers, int LastDir, int Horizon, int BeamWidth, CAiPlanNode &Best)
{
	static const int s_aDirs[3] = {0, -1, 1};
	const int AimCount = 24;

	std::vector<CAiPlanNode> vBeam;
	CAiPlanNode Root;
	Root.m_Sim = BaseSim;
	Root.m_FirstDir = UserDir;
	Root.m_FirstJump = UserJump ? 1 : 0;
	Root.m_FirstHook = 0;
	Root.m_FirstAim = vec2(0.0f, 0.0f);
	Root.m_Cost = 0;
	Root.m_Dev = 0;
	vBeam.push_back(Root);

	for(int Depth = 0; Depth < Horizon; Depth++)
	{
		std::vector<CAiPlanNode> vNext;
		vNext.reserve(vBeam.size() * 8);
		for(const CAiPlanNode &Node : vBeam)
		{
			for(int Di = 0; Di < 3; Di++)
			{
				for(int Ji = 0; Ji < 2; Ji++)
				{
					bool aHook[33];
					vec2 aAim[33];
					int HookCount = 1;
					if(Depth <= 2 && bAllowHook && Node.m_Sim.m_HookState == HOOK_IDLE)
					{
						for(int A = 0; A < AimCount; A++)
						{
							const float Ang = (float)A / (float)AimCount * 2.0f * pi;
							aHook[A] = true;
							aAim[A] = vec2(cosf(Ang), sinf(Ang));
						}
						aHook[AimCount] = false;
						aAim[AimCount] = vec2(0.0f, 0.0f);
						HookCount = AimCount + 1;
					}
					else if(Node.m_Sim.m_HookState == HOOK_FLYING || Node.m_Sim.m_HookState == HOOK_GRABBED)
					{
						// Both: keep holding the hook, and let it go.
						aHook[0] = true;
						aAim[0] = Node.m_Sim.m_HookState == HOOK_GRABBED ? vec2(0.0f, 0.0f) : UserAim;
						if(aAim[0].x == 0.0f && aAim[0].y == 0.0f)
							aAim[0] = vec2(0.0f, -1.0f);
						aHook[1] = false;
						aAim[1] = vec2(0.0f, 0.0f);
						HookCount = 2;
					}
					else
					{
						aHook[0] = false;
						aAim[0] = vec2(0.0f, 0.0f);
					}
					for(int Hi = 0; Hi < HookCount; Hi++)
					{
						const int Dir = s_aDirs[Di];
						const bool Jump = Ji != 0;
						CAiPlanNode Child = Node;
						AiAvoidStep(pCol, &Child.m_Sim, Dir, Jump, aHook[Hi], aAim[Hi]);
						if(Depth == 0)
						{
							Child.m_FirstDir = Dir;
							Child.m_FirstJump = Jump ? 1 : 0;
							Child.m_FirstHook = aHook[Hi] ? 1 : 0;
							Child.m_FirstAim = aAim[Hi];
						}
						if(AiInDanger(pCol, Child.m_Sim.m_Pos, Child.m_Sim.m_Tick, bProjectiles, bLasers))
						{
							// Dying early is worse than dying late.
							Child.m_Cost += 5000000 + 200000 * (Horizon - Depth);
						}
						else
						{
							Child.m_Cost += (long long)AiDangerCost(pCol, Child.m_Sim.m_Pos, Child.m_Sim.m_Tick, bProjectiles, bLasers);
						}
						if(Dir != UserDir)
							Child.m_Dev += 1;
						if(Jump != UserJump)
							Child.m_Dev += 1;
						if(Dir != LastDir)
							Child.m_Dev += 2;
						vNext.push_back(Child);
					}
				}
			}
		}
		std::sort(vNext.begin(), vNext.end(), AiPlanBetter);
		if((int)vNext.size() > BeamWidth)
			vNext.resize(BeamWidth);
		vBeam.swap(vNext);
	}
	if(vBeam.empty())
		return false;
	Best = vBeam.front();
	return true;
}

// Kinetix / KRX style greedy avoid: score single actions by how many ticks the
// tee survives, then pick the action with the longest life.
inline bool AiKInDanger(const CCollision *pCol, vec2 Pos, int Tick, bool bProjectiles, bool bLasers, bool bUltra)
{
	if(AiInDanger(pCol, Pos, Tick, bProjectiles, bLasers))
		return true;
	if(bUltra && AiNearPlayer(Pos, 22.0f))
		return true;
	return false;
}

inline int AiKLife(const CCollision *pCol, const CAiAvoidSim &Base, int Dir, bool Jump, bool Hook, vec2 Aim, int Ticks, bool bProjectiles, bool bLasers, bool bUltra)
{
	CAiAvoidSim Sim = Base;
	for(int i = 0; i < Ticks; i++)
	{
		AiAvoidStep(pCol, &Sim, Dir, Jump, Hook, Aim);
		if(AiKInDanger(pCol, Sim.m_Pos, Sim.m_Tick, bProjectiles, bLasers, bUltra))
			return i;
	}
	return 9999;
}

inline bool AiKDecide(const CCollision *pCol, const CAiAvoidSim &Base, int UserDir, bool UserJump, bool UserHook, vec2 UserAim, int Mode, bool bProjectiles, bool bLasers, CAiPlanNode *pBest)
{
	// Mode 1 = Kinetix Base, Mode 2 = KRX Ultra.
	const int CheckTicks = Mode == 2 ? 40 : 26;
	const int KickTicks = 26;
	const bool bUltra = Mode == 2;
	const int ReturnLife = AiKLife(pCol, Base, UserDir, UserJump, UserHook, UserAim, KickTicks, bProjectiles, bLasers, bUltra);
	if(ReturnLife == 9999)
		return false;

	struct CKAction
	{
		int m_Dir;
		bool m_Jump;
		bool m_Hook;
		vec2 m_Aim;
		int m_Life;
	};
	CKAction Best = {UserDir, false, UserHook, UserAim, ReturnLife};
	static const int s_aOrder[6][2] = {{0, 0}, {0, 1}, {1, 0}, {-1, 0}, {1, 1}, {-1, 1}};
	for(int A = 0; A < 6; A++)
	{
		const int D = s_aOrder[A][0];
		const bool H = s_aOrder[A][1] != 0;
		if(H && UserHook)
			continue;
		const int Life = AiKLife(pCol, Base, D, false, H, UserAim, CheckTicks, bProjectiles, bLasers, bUltra);
		if(Life > Best.m_Life)
		{
			Best.m_Dir = D;
			Best.m_Jump = false;
			Best.m_Hook = H;
			Best.m_Aim = UserAim;
			Best.m_Life = Life;
			if(Life == 9999)
				break;
		}
	}
	// KRX Ultra also tries jumping.
	if(bUltra && Best.m_Life < 9999)
	{
		for(int A = 0; A < 3; A++)
		{
			const int D = A - 1;
			const int Life = AiKLife(pCol, Base, D, true, UserHook, UserAim, CheckTicks, bProjectiles, bLasers, bUltra);
			if(Life > Best.m_Life)
			{
				Best.m_Dir = D;
				Best.m_Jump = true;
				Best.m_Hook = UserHook;
				Best.m_Aim = UserAim;
				Best.m_Life = Life;
				if(Life == 9999)
					break;
			}
		}
	}
	// Aim sweep: look for a hook target around the mouse aim.
	if(Best.m_Life < 9999 && !UserHook)
	{
		const int AimAngles = Mode == 2 ? 24 : 12;
		const float Fov = Mode == 2 ? 2.0f * pi : pi * 0.5f;
		const float BaseAngle = (UserAim.x == 0.0f && UserAim.y == 0.0f) ? (-pi * 0.5f) : angle(UserAim);
		for(int I = 0; I < AimAngles; I++)
		{
			const float Ang = BaseAngle - Fov * 0.5f + Fov * ((float)I + 0.5f) / (float)AimAngles;
			const vec2 Aim(cosf(Ang), sinf(Ang));
			for(int D = -1; D <= 1; D++)
			{
				const int Life = AiKLife(pCol, Base, D, false, true, Aim, CheckTicks, bProjectiles, bLasers, bUltra);
				if(Life > Best.m_Life)
				{
					Best.m_Dir = D;
					Best.m_Jump = false;
					Best.m_Hook = true;
					Best.m_Aim = Aim;
					Best.m_Life = Life;
					if(Life == 9999)
						break;
				}
			}
			if(Best.m_Life == 9999)
				break;
		}
	}
	if(Best.m_Dir == UserDir && !Best.m_Jump && Best.m_Hook == UserHook)
		return false;
	pBest->m_FirstDir = Best.m_Dir;
	pBest->m_FirstJump = Best.m_Jump ? 1 : 0;
	pBest->m_FirstHook = Best.m_Hook ? 1 : 0;
	pBest->m_FirstAim = Best.m_Aim;
	return true;
}

// Searches input sequences for the next ticks (direction, jump and hook) with
// the real movement physics, so the tee can escape freeze, lasers and bad
// situations. It keeps the user's input whenever that is safe.
// When the tee is falling and no steering helps, it fires the hook at a solid
// tile, keeps the hook held while it flies and pulls, and releases it once the
// tee is safe on ground.
inline bool AiAvoidFreezeInput(const CCollision *pCol, vec2 Pos, vec2 Vel, CNetObj_PlayerInput *pInput, bool *pJumpToggle, int HookState, vec2 HookPos, vec2 HookDir)
{
	// Undo the previous tick's override if the game still carries it, so the
	// avoider never leaves a key stuck down.
	static bool s_ForcedDir = false;
	static int s_ForcedDirFrom = 0;
	static int s_ForcedDirTo = 0;
	static bool s_ForcedJump = false;
	static int s_ForcedJumpFrom = 0;
	static bool s_ForcedHook = false;
	static int s_ForcedHookFrom = 0;
	static int s_ForcedTargetFromX = 0;
	static int s_ForcedTargetFromY = 0;
	static int s_LastDir = 0;
	static int s_LastDirAge = 0;
	// Rescue hook state: 0 none, 1 hook flying, 2 hook grabbed.
	static int s_RescuePhase = 0;
	static vec2 s_RescueAim = vec2(0.0f, 0.0f);
	static int s_RescueTicks = 0;
	static int s_RescueCooldown = 0;
	if(s_RescueCooldown > 0)
		s_RescueCooldown--;

	if(s_ForcedDir && pInput->m_Direction == s_ForcedDirTo)
		pInput->m_Direction = s_ForcedDirFrom;
	if(s_ForcedJump && pInput->m_Jump == 1)
		pInput->m_Jump = s_ForcedJumpFrom;
	if(s_ForcedHook)
	{
		if(pInput->m_Hook == 1)
			pInput->m_Hook = s_ForcedHookFrom;
		pInput->m_TargetX = s_ForcedTargetFromX;
		pInput->m_TargetY = s_ForcedTargetFromY;
	}
	s_ForcedDir = false;
	s_ForcedJump = false;
	s_ForcedHook = false;

	// The simulation uses the same hook state values as CCharacterCore.
	const int SimHook = HookState;
	const bool HookIdle = HookState == HOOK_IDLE;
	if(s_RescuePhase > 0 && SimHook != HOOK_FLYING && SimHook != HOOK_GRABBED)
	{
		// The hook retracted, was released or missed.
		s_RescuePhase = 0;
		s_RescueTicks = 0;
	}

	const int UserDir = pInput->m_Direction;
	const bool UserJump = (pInput->m_Jump & 1) != 0;
	const bool UserHook = (pInput->m_Hook & 1) != 0;
	vec2 UserAim = vec2(0.0f, 0.0f);
	{
		const float AimLen = sqrtf((float)pInput->m_TargetX * (float)pInput->m_TargetX + (float)pInput->m_TargetY * (float)pInput->m_TargetY);
		if(AimLen > 0.001f)
			UserAim = vec2((float)pInput->m_TargetX / AimLen, (float)pInput->m_TargetY / AimLen);
	}
	const bool Grounded = pCol->IsOnGround(Pos, 28.0f);
	// Look far ahead: 0.5 s on ground and about 1 s in the air.
	int Horizon = IosAiGetInt(0);
	if(Horizon < 8)
		Horizon = 8;
	else if(Horizon > 20)
		Horizon = 20;
	Horizon *= 3;
	if(!Grounded)
		Horizon += 24;
	if(Horizon > 96)
		Horizon = 96;
	const int BeamWidth = 40;
	const bool bUseHook = IosAiGetFlag(4) != 0;
	const bool bLasers = IosAiGetFlag(5) != 0;
	const bool bProjectiles = IosAiGetFlag(6) != 0;

	CAiAvoidSim BaseSim;
	BaseSim.m_Pos = Pos;
	BaseSim.m_Vel = Vel;
	BaseSim.m_Grounded = Grounded;
	BaseSim.m_JumpHeld = UserJump;
	BaseSim.m_HookState = SimHook;
	BaseSim.m_HookPos = (SimHook == HOOK_FLYING || SimHook == HOOK_GRABBED) ? HookPos : Pos;
	BaseSim.m_HookDir = SimHook == HOOK_FLYING ? HookDir : vec2(0.0f, 0.0f);
	BaseSim.m_HookTeleBase = Pos;
	BaseSim.m_NewHook = false;
	BaseSim.m_HookTick = 0;
	BaseSim.m_Tick = 0;

	// Active rescue: hold the hook only while it flies or pulls, and let go as
	// soon as the tee is in a safe spot (or the hook did not help in time).
	if(s_RescuePhase > 0)
	{
		s_RescueTicks++;
		if(s_RescueAim.x == 0.0f && s_RescueAim.y == 0.0f)
		{
			const float Len = length(HookPos - Pos);
			s_RescueAim = Len > 0.001f ? (HookPos - Pos) / Len : vec2(0.0f, -1.0f);
		}
		const bool bSafeNow = Grounded && !AiAtFreezeEdge(pCol, Pos, 0, bLasers) && !(bProjectiles && AiNearProjectile(Pos, 30.0f));
		// Does holding this hook pull the tee into danger? Then let go right away.
		bool bPullBad = false;
		{
			CAiAvoidSim T = BaseSim;
			for(int i = 0; i < 14; i++)
			{
				AiAvoidStep(pCol, &T, UserDir, UserJump, true, s_RescueAim);
				if(AiInDanger(pCol, T.m_Pos, T.m_Tick, bProjectiles, bLasers))
				{
					bPullBad = true;
					break;
				}
			}
		}
		// Release in every case that must end the rescue: safe on ground, hook
		// pulls into danger, hangs too long and only holds the tee, or it never grabbed anything.
		const bool bLetGo = bSafeNow || bPullBad || (SimHook == HOOK_GRABBED && s_RescueTicks >= 40) || (SimHook == HOOK_FLYING && s_RescueTicks >= 14);
		if(bLetGo)
		{
			pInput->m_Hook = 0;
			pInput->m_TargetX = s_ForcedTargetFromX;
			pInput->m_TargetY = s_ForcedTargetFromY;
			s_ForcedHook = false;
			s_RescuePhase = 0;
			s_RescueTicks = 0;
			s_RescueAim = vec2(0.0f, 0.0f);
			s_RescueCooldown = 50;
			return true;
		}
		s_ForcedHook = true;
		s_ForcedHookFrom = pInput->m_Hook;
		s_ForcedTargetFromX = pInput->m_TargetX;
		s_ForcedTargetFromY = pInput->m_TargetY;
		pInput->m_Hook = 1;
		pInput->m_TargetX = (int)(s_RescueAim.x * 100.0f);
		pInput->m_TargetY = (int)(s_RescueAim.y * 100.0f);

		// Hold the hook while flying or pulling: steer away from danger.
		CAiAvoidSim UserSim = BaseSim;
		bool bSafe = true;
		for(int i = 0; i < Horizon && bSafe; i++)
		{
			AiAvoidStep(pCol, &UserSim, UserDir, UserJump, true, s_RescueAim);
			if(AiInDanger(pCol, UserSim.m_Pos, UserSim.m_Tick, bProjectiles, bLasers))
				bSafe = false;
		}
		if(bSafe)
			return true;
		CAiPlanNode Best;
		if(AiSearchPlan(pCol, BaseSim, UserDir, UserJump, UserAim, false, bProjectiles, bLasers, s_LastDir, Horizon, BeamWidth, Best))
		{
			const int BestDir = Best.m_FirstDir;
			const bool BestJump = Best.m_FirstJump != 0;
			if(BestDir != UserDir)
			{
				s_ForcedDir = true;
				s_ForcedDirFrom = UserDir;
				s_ForcedDirTo = BestDir;
				pInput->m_Direction = BestDir;
			}
			if(BestJump && !UserJump)
			{
				s_ForcedJump = true;
				s_ForcedJumpFrom = pInput->m_Jump;
				pInput->m_Jump = 1;
				*pJumpToggle = true;
			}
			s_LastDir = BestDir;
			s_LastDirAge = 4;
		}
		return true;
	}

	const int AvoidMode = IosAiGetInt(3);
	if(AvoidMode >= 1)
	{
		CAiPlanNode KBest;
		if(!AiKDecide(pCol, BaseSim, UserDir, UserJump, UserHook, UserAim, AvoidMode, bProjectiles, bLasers, &KBest))
			return false;
		if(KBest.m_FirstDir != UserDir)
		{
			s_ForcedDir = true;
			s_ForcedDirFrom = UserDir;
			s_ForcedDirTo = KBest.m_FirstDir;
			pInput->m_Direction = KBest.m_FirstDir;
		}
		if(KBest.m_FirstJump != 0 && !UserJump)
		{
			s_ForcedJump = true;
			s_ForcedJumpFrom = pInput->m_Jump;
			pInput->m_Jump = 1;
			*pJumpToggle = true;
		}
		else if(KBest.m_FirstJump == 0 && UserJump)
			pInput->m_Jump = 0;
		if(KBest.m_FirstHook != 0 && HookIdle)
		{
			s_ForcedHook = true;
			s_ForcedHookFrom = pInput->m_Hook;
			s_ForcedTargetFromX = pInput->m_TargetX;
			s_ForcedTargetFromY = pInput->m_TargetY;
			pInput->m_Hook = 1;
			pInput->m_TargetX = (int)(KBest.m_FirstAim.x * 100.0f);
			pInput->m_TargetY = (int)(KBest.m_FirstAim.y * 100.0f);
			s_RescuePhase = 1;
			s_RescueAim = KBest.m_FirstAim;
			s_RescueTicks = 0;
		}
		s_LastDir = pInput->m_Direction;
		s_LastDirAge = 4;
		return true;
	}

	// Is the user's own input safe for the whole horizon? Then do nothing.
	{
		CAiAvoidSim Sim = BaseSim;
		bool bSafe = true;
		for(int i = 0; i < Horizon && bSafe; i++)
		{
			AiAvoidStep(pCol, &Sim, UserDir, UserJump, UserHook, UserAim);
			if(AiInDanger(pCol, Sim.m_Pos, Sim.m_Tick, bProjectiles, bLasers))
				bSafe = false;
		}
		if(bSafe)
		{
			s_LastDirAge = 0;
			return false;
		}
	}

	if(s_LastDirAge <= 0)
	{
		s_LastDir = UserDir;
		s_LastDirAge = 0;
	}
	const int DevLastDir = s_LastDirAge > 0 ? s_LastDir : UserDir;
	CAiPlanNode Best;
	const bool bAllowHook = bUseHook && HookIdle && s_RescueCooldown == 0;
	if(!AiSearchPlan(pCol, BaseSim, UserDir, UserJump, UserAim, bAllowHook, bProjectiles, bLasers, DevLastDir, Horizon, BeamWidth, Best))
		return false;
	const int BestDir = Best.m_FirstDir;
	const bool BestJump = Best.m_FirstJump != 0;
	const bool BestHookFire = Best.m_FirstHook != 0 && !UserHook && HookIdle;
	if(BestDir == UserDir && BestJump == UserJump && !BestHookFire)
		return false;
	if(BestDir != UserDir)
	{
		s_ForcedDir = true;
		s_ForcedDirFrom = UserDir;
		s_ForcedDirTo = BestDir;
		pInput->m_Direction = BestDir;
	}
	s_LastDir = BestDir;
	s_LastDirAge = 4;
	if(BestJump && !UserJump)
	{
		s_ForcedJump = true;
		s_ForcedJumpFrom = pInput->m_Jump;
		pInput->m_Jump = 1;
		*pJumpToggle = true;
	}
	if(BestHookFire)
	{
		s_ForcedHook = true;
		s_ForcedHookFrom = pInput->m_Hook;
		s_ForcedTargetFromX = pInput->m_TargetX;
		s_ForcedTargetFromY = pInput->m_TargetY;
		pInput->m_Hook = 1;
		pInput->m_TargetX = (int)(Best.m_FirstAim.x * 100.0f);
		pInput->m_TargetY = (int)(Best.m_FirstAim.y * 100.0f);
		s_RescuePhase = 1;
		s_RescueAim = Best.m_FirstAim;
		s_RescueTicks = 0;
	}
	s_LastDirAge--;
	return true;
}

#endif // CONF_PLATFORM_IOS

#endif
