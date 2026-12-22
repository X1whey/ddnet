#ifndef GAME_CLIENT_AI_AVOID_H
#define GAME_CLIENT_AI_AVOID_H

#include <algorithm>
#include <cmath>
#include <vector>
#include <base/vmath.h>
#include <generated/protocol.h>
#include <game/collision.h>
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
inline bool AiTouchesFreeze(const CCollision *pCol, vec2 Pos)
{
	static const vec2 s_aSamples[] = {
		vec2(0.0f, 0.0f),
		vec2(-14.0f, 0.0f),
		vec2(14.0f, 0.0f),
		vec2(0.0f, -14.0f),
		vec2(0.0f, 14.0f),
		vec2(-10.0f, -10.0f),
		vec2(10.0f, -10.0f),
		vec2(-10.0f, 10.0f),
		vec2(10.0f, 10.0f),
	};
	for(const vec2 &Off : s_aSamples)
	{
		if(AiIsFreezeAt(pCol, Pos + Off))
			return true;
	}
	return false;
}

// True when there is any freeze tile near the tee, so the simulation is skipped
// when it cannot matter.
inline bool AiNearFreeze(const CCollision *pCol, vec2 Pos)
{
	for(int dy = -3; dy <= 3; dy++)
	{
		for(int dx = -3; dx <= 3; dx++)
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
			Cost += (34.0f - Dist) * 1.5f;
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
		if(Dist < 26.0f)
			Cost += 120.0f;
		else if(Dist < 44.0f)
			Cost += (44.0f - Dist) * 2.0f;
	}
	return Cost;
}

inline bool AiNearProjectile(vec2 Pos, float Radius)
{
	for(const CAiProjectile &P : AiProjectileList())
	{
		if(distance(Pos, P.m_Pos) < Radius)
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

struct CAiAvoidSim
{
	vec2 m_Pos;
	vec2 m_Vel;
	bool m_Grounded;
	bool m_JumpHeld;
	int m_HookState; // 0 idle, 1 flying, 2 grabbed, 3 retracted
	vec2 m_HookPos;
	vec2 m_HookDir;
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
		if(pSim->m_HookState == 0 || pSim->m_HookState == 3)
		{
			if(pSim->m_HookState == 0)
			{
				pSim->m_HookState = 1;
				pSim->m_HookPos = pSim->m_Pos + Aim * 42.0f;
				pSim->m_HookDir = Aim;
				pSim->m_HookTick = 0;
			}
		}
	}
	else
	{
		pSim->m_HookState = 0;
		pSim->m_HookPos = pSim->m_Pos;
	}
	if(pSim->m_HookState == 1)
	{
		// flying: 80 px per tick, max length 380, attaches only to solid tiles
		vec2 NewPos = pSim->m_HookPos + pSim->m_HookDir * 80.0f;
		if(distance(pSim->m_Pos, NewPos) > 380.0f)
		{
			pSim->m_HookState = 3;
			NewPos = pSim->m_Pos + normalize(NewPos - pSim->m_Pos) * 380.0f;
		}
		if(pSim->m_HookState == 1)
		{
			vec2 Col;
			int Hit = pCol->IntersectLineTeleHook(pSim->m_HookPos, NewPos, &Col, nullptr, nullptr);
			if(Hit == TILE_SOLID)
			{
				pSim->m_HookState = 2;
				pSim->m_HookPos = Col;
				pSim->m_HookTick = 0;
			}
			else if(Hit)
			{
				pSim->m_HookState = 3;
			}
			else
			{
				pSim->m_HookPos = NewPos;
			}
		}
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
	if(pSim->m_HookState == 2)
	{
		if(distance(pSim->m_HookPos, pSim->m_Pos) > 46.0f)
		{
			vec2 HookVel = normalize(pSim->m_HookPos - pSim->m_Pos) * 3.0f;
			if(HookVel.y > 0)
				HookVel.y *= 0.3f;
			if((HookVel.x < 0 && Dir < 0) || (HookVel.x > 0 && Dir > 0))
				HookVel.x *= 0.95f;
			else
				HookVel.x *= 0.75f;
			vec2 NewVel = pSim->m_Vel + HookVel;
			if(length(NewVel) < 15.0f || length(NewVel) < length(pSim->m_Vel))
				pSim->m_Vel = NewVel;
		}
		pSim->m_HookTick++;
		if(pSim->m_HookTick > 62)
		{
			pSim->m_HookState = 3;
			pSim->m_HookTick = 0;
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
			if(Dist < 48.0f)
				Cost += (48.0f - Dist) * 0.8f;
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
		vec2(-15.0f, 0.0f), vec2(15.0f, 0.0f), vec2(0.0f, -15.0f), vec2(0.0f, 15.0f),
		vec2(-11.0f, -11.0f), vec2(11.0f, -11.0f), vec2(-11.0f, 11.0f), vec2(11.0f, 11.0f),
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
	int m_Cost;
	int m_Dev;
};

inline int AiPlanScore(const CAiPlanNode &N)
{
	return N.m_Cost * 64 + N.m_Dev;
}

inline bool AiPlanBetter(const CAiPlanNode &A, const CAiPlanNode &B)
{
	return AiPlanScore(A) < AiPlanScore(B);
}

// Runs beam search over direction, jump and hook inputs.
// bAllowHook: try firing the hook in several directions on the first tick.
inline bool AiSearchPlan(const CCollision *pCol, const CAiAvoidSim &BaseSim, int UserDir, bool UserJump, bool UserHook, bool bAllowHook, bool bProjectiles, bool bLasers, int LastDir, int Horizon, int BeamWidth, CAiPlanNode &Best)
{
	static const vec2 s_aAims[16] = {
		vec2(1.0f, 0.0f), vec2(0.9239f, 0.3827f), vec2(0.7071f, 0.7071f), vec2(0.3827f, 0.9239f),
		vec2(0.0f, 1.0f), vec2(-0.3827f, 0.9239f), vec2(-0.7071f, 0.7071f), vec2(-0.9239f, 0.3827f),
		vec2(-1.0f, 0.0f), vec2(-0.9239f, -0.3827f), vec2(-0.7071f, -0.7071f), vec2(-0.3827f, -0.9239f),
		vec2(0.0f, -1.0f), vec2(0.3827f, -0.9239f), vec2(0.7071f, -0.7071f), vec2(0.9239f, -0.3827f),
	};
	static const int s_aDirs[3] = {0, -1, 1};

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
					bool aHook[17];
					vec2 aAim[17];
					int HookCount = 1;
					if(Depth == 0 && bAllowHook && Node.m_Sim.m_HookState == 0 && !UserHook)
					{
						for(int A = 0; A < 16; A++)
						{
							aHook[A] = true;
							aAim[A] = s_aAims[A];
						}
						aHook[16] = false;
						aAim[16] = vec2(0.0f, 0.0f);
						HookCount = 17;
					}
					else
					{
						aHook[0] = Node.m_Sim.m_HookState != 0;
						if(Depth == 0 && Node.m_Sim.m_HookState == 0 && UserHook)
							aHook[0] = true;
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
						if(AiAtFreezeEdge(pCol, Child.m_Sim.m_Pos, Child.m_Sim.m_Tick, bLasers))
							Child.m_Cost += 100000 * (Horizon - Depth);
						else
						{
							const float Danger = AiDangerCost(pCol, Child.m_Sim.m_Pos, Child.m_Sim.m_Tick, bProjectiles, bLasers);
							Child.m_Cost += (int)(Danger * (Horizon - Depth) * 0.5f);
						}
						if(Dir != UserDir)
							Child.m_Dev += Dir == 0 ? 1 : 3;
						if(Jump != UserJump)
							Child.m_Dev += 2;
						if(Dir != LastDir)
							Child.m_Dev += 8;
						if(Depth == 0 && aHook[Hi] && !UserHook)
							Child.m_Dev += 1;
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

// Searches input sequences for the next ticks (direction, jump and hook) with
// the real movement physics, so the tee can escape freeze, lasers and bad
// situations. It keeps the user's input whenever that is safe.
inline bool AiAvoidFreezeInput(const CCollision *pCol, vec2 Pos, vec2 Vel, CNetObj_PlayerInput *pInput, bool *pJumpToggle, bool bHooked)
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
	// When the tee is currently hooked by the player, stand back and let the
	// player fly.
	if(bHooked)
		return false;

	const int UserDir = pInput->m_Direction;
	const bool UserJump = (pInput->m_Jump & 1) != 0;
	const bool UserHook = (pInput->m_Hook & 1) != 0;
	const bool Grounded = pCol->IsOnGround(Pos, 28.0f);
	int Horizon = IosAiGetInt(0);
	if(Horizon < 8)
		Horizon = 8;
	else if(Horizon > 20)
		Horizon = 20;
	const int BeamWidth = 20;
	const bool bUseHook = IosAiGetFlag(4) != 0;
	const bool bLasers = IosAiGetFlag(5) != 0;
	const bool bProjectiles = IosAiGetFlag(6) != 0;

	CAiAvoidSim BaseSim;
	BaseSim.m_Pos = Pos;
	BaseSim.m_Vel = Vel;
	BaseSim.m_Grounded = Grounded;
	BaseSim.m_JumpHeld = UserJump;
	BaseSim.m_HookState = 0;
	BaseSim.m_HookTick = 0;
	BaseSim.m_Tick = 0;

	// Is the user's own input safe for the whole horizon? Then do nothing.
	{
		CAiAvoidSim Sim = BaseSim;
		bool bSafe = true;
		for(int i = 0; i < Horizon && bSafe; i++)
		{
			AiAvoidStep(pCol, &Sim, UserDir, UserJump, UserHook, vec2(0.0f, 0.0f));
			if(AiTouchesFreeze(pCol, Sim.m_Pos) || (bLasers && AiNearLaser(Sim.m_Pos, 22.0f, Sim.m_Tick)) || (bProjectiles && AiNearProjectile(Sim.m_Pos, 22.0f)))
				bSafe = false;
		}
		if(bSafe)
		{
			s_LastDirAge = 0;
			return false;
		}
	}

	if(s_LastDirAge <= 0)
		s_LastDir = UserDir;
	CAiPlanNode Best;
	if(!AiSearchPlan(pCol, BaseSim, UserDir, UserJump, UserHook, false, bProjectiles, bLasers, s_LastDir, Horizon, BeamWidth, Best))
		return false;
	if(Best.m_Cost > 0 && bUseHook)
	{
		// No safe plan without the hook: try firing it in 16 directions.
		CAiPlanNode BestHook;
		if(AiSearchPlan(pCol, BaseSim, UserDir, UserJump, UserHook, true, bProjectiles, bLasers, s_LastDir, Horizon, BeamWidth, BestHook))
		{
			if(AiPlanScore(BestHook) < AiPlanScore(Best))
				Best = BestHook;
		}
	}
	const int BestDir = Best.m_FirstDir;
	const bool BestJump = Best.m_FirstJump != 0;
	const bool BestHookFire = Best.m_FirstHook != 0 && !UserHook;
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
	}
	s_LastDirAge--;
	return true;
}

#endif // CONF_PLATFORM_IOS

#endif
