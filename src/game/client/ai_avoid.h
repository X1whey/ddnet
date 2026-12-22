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

inline bool AiIsFreezeTile(int T)
{
	return T == TILE_FREEZE || T == TILE_DFREEZE || T == TILE_LFREEZE;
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
	for(int dy = -5; dy <= 5; dy++)
	{
		for(int dx = -7; dx <= 7; dx++)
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

inline bool AiNearLaser(vec2 Pos)
{
	for(const CAiLaser &L : AiLaserList())
	{
		if(AiPointSegmentDist(Pos, L.m_From, L.m_To) < 20.0f)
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
	bool m_Hooked;
	vec2 m_HookPos;
	int m_HookTick;
};

inline void AiAvoidStep(const CCollision *pCol, CAiAvoidSim *pSim, int Dir, bool Jump, bool Hook = false, vec2 Aim = vec2(0.0f, 0.0f))
{
	// Same tuning as src/game/tuning.h with SERVER_TICK_SPEED = 50.
	const bool Grounded = pCol->IsOnGround(pSim->m_Pos, 28.0f);
	pSim->m_Vel.y += 0.5f;
	const float MaxSpeed = Grounded ? 10.0f : (250.0f / 50.0f);
	const float Accel = Grounded ? (100.0f / 50.0f) : 1.5f;
	const float Friction = Grounded ? 0.5f : 0.95f;
	if(Jump && !pSim->m_JumpHeld && Grounded)
		pSim->m_Vel.y = -13.2f;
	pSim->m_JumpHeld = Jump;
	if(!Hook)
	{
		pSim->m_Hooked = false;
		pSim->m_HookTick = 0;
	}
	else if(!pSim->m_Hooked && Aim.x != 0.0f || !pSim->m_Hooked && Aim.y != 0.0f)
	{
		// Fire the hook: cast a ray up to hook length and grab the solid tile.
		const vec2 Target = pSim->m_Pos + Aim * 380.0f;
		vec2 Hit, Before;
		if(pCol->IntersectLine(pSim->m_Pos, Target, &Hit, &Before) != 0)
		{
			pSim->m_Hooked = true;
			pSim->m_HookPos = Before;
			pSim->m_HookTick = 0;
		}
	}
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
	if(pSim->m_Hooked)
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
		if(pSim->m_HookTick > 60)
		{
			pSim->m_Hooked = false;
			pSim->m_HookTick = 0;
		}
	}
	bool bNewGrounded = false;
	pCol->MoveBox(&pSim->m_Pos, &pSim->m_Vel, vec2(28.0f, 28.0f), vec2(0.0f, 0.0f), &bNewGrounded);
	pSim->m_Grounded = bNewGrounded;
}

inline bool AiAtFreezeEdge(const CCollision *pCol, vec2 Pos)
{
	if(AiNearLaser(Pos))
		return true;
	if(AiTouchesFreeze(pCol, Pos))
		return true;
	static const vec2 s_aEdge[] = {
		vec2(-15.0f, 0.0f), vec2(15.0f, 0.0f), vec2(0.0f, -15.0f), vec2(0.0f, 15.0f),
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
	bool m_HookHeld;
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

// Searches input sequences for the next ticks (direction, jump and hook) with
// the real movement physics, so the tee can escape freeze even when one tick
// is not enough. It keeps the user's input whenever that is safe.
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
	// player fly. The hook state is tracked by the game, not simulated yet.
	if(bHooked)
		return false;

	const int UserDir = pInput->m_Direction;
	const bool UserJump = (pInput->m_Jump & 1) != 0;
	const bool UserHook = (pInput->m_Hook & 1) != 0;
	const bool Grounded = pCol->IsOnGround(Pos, 28.0f);
	const int Horizon = 12;
	const int BeamWidth = 16;

	CAiAvoidSim BaseSim;
	BaseSim.m_Pos = Pos;
	BaseSim.m_Vel = Vel;
	BaseSim.m_Grounded = Grounded;
	BaseSim.m_JumpHeld = UserJump;
	BaseSim.m_Hooked = false;
	BaseSim.m_HookTick = 0;

	// Is the user's own input safe for the whole horizon? Then do nothing.
	{
		CAiAvoidSim Sim = BaseSim;
		bool bSafe = true;
		for(int i = 0; i < Horizon && bSafe; i++)
		{
			AiAvoidStep(pCol, &Sim, UserDir, UserJump, UserHook, vec2(0.0f, 0.0f));
			if(AiAtFreezeEdge(pCol, Sim.m_Pos))
				bSafe = false;
		}
		if(bSafe)
			return false;
	}

	// Eight hook aim directions.
	static const vec2 s_aAims[8] = {
		vec2(-1.0f, 0.0f), vec2(1.0f, 0.0f), vec2(0.0f, -1.0f), vec2(0.0f, 1.0f),
		vec2(-0.7071f, -0.7071f), vec2(0.7071f, -0.7071f), vec2(-0.7071f, 0.7071f), vec2(0.7071f, 0.7071f),
	};
	static const int s_aDirs[3] = {0, -1, 1};

	std::vector<CAiPlanNode> vBeam;
	CAiPlanNode Root;
	Root.m_Sim = BaseSim;
	Root.m_HookHeld = UserHook;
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
		vNext.reserve(vBeam.size() * 12);
		for(const CAiPlanNode &Node : vBeam)
		{
			for(int Di = 0; Di < 3; Di++)
			{
				for(int Ji = 0; Ji < 2; Ji++)
				{
					// Hook options: at the first tick try firing in 8 directions
					// (or keeping a hook already fired).
					int HookCount = 1;
					bool aHook[9];
					vec2 aAim[9];
					if(Depth == 0)
					{
						if(Node.m_Sim.m_Hooked)
						{
							aHook[0] = true;
							aAim[0] = vec2(0.0f, 0.0f);
							aHook[1] = false;
							aAim[1] = vec2(0.0f, 0.0f);
							HookCount = 2;
						}
						else if(!UserHook)
						{
							for(int A = 0; A < 8; A++)
							{
								aHook[A] = true;
								aAim[A] = s_aAims[A];
							}
							aHook[8] = false;
							aAim[8] = vec2(0.0f, 0.0f);
							HookCount = 9;
						}
					}
					if(Depth > 0 && Node.m_Sim.m_Hooked)
					{
						aHook[0] = true;
						aAim[0] = vec2(0.0f, 0.0f);
					}
					else if(Depth > 0)
					{
						aHook[0] = false;
						aAim[0] = vec2(0.0f, 0.0f);
					}
					for(int Hi = 0; Hi < HookCount; Hi++)
					{
						const int Dir = s_aDirs[Di];
						const bool Jump = Ji != 0;
						const bool Hook = aHook[Hi];
						CAiPlanNode Child = Node;
						AiAvoidStep(pCol, &Child.m_Sim, Dir, Jump, Hook, aAim[Hi]);
						if(Depth == 0)
						{
							Child.m_FirstDir = Dir;
							Child.m_FirstJump = Jump ? 1 : 0;
							Child.m_FirstHook = Hook ? 1 : 0;
							Child.m_FirstAim = aAim[Hi];
						}
						if(AiAtFreezeEdge(pCol, Child.m_Sim.m_Pos))
							Child.m_Cost += 100000 * (Horizon - Depth);
						if(Dir != UserDir)
							Child.m_Dev += Dir == 0 ? 1 : 3;
						if(Jump != UserJump)
							Child.m_Dev += 2;
						if(Depth == 0 && Hook && !UserHook)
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
	const CAiPlanNode &Best = vBeam.front();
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
	return true;
}

#endif // CONF_PLATFORM_IOS

#endif
