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

struct CAiAvoidSim
{
	vec2 m_Pos;
	vec2 m_Vel;
	bool m_Grounded;
	bool m_JumpHeld;
};

inline void AiAvoidStep(const CCollision *pCol, CAiAvoidSim *pSim, int Dir, bool Jump)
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
	vec2 m_Pos;
	vec2 m_Vel;
	bool m_Grounded;
	bool m_JumpHeld;
	int m_FirstDir;
	int m_FirstJump;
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

// Searches input sequences for the next ticks (dir + jump) with the real
// movement physics, so the tee can escape freeze even when one tick is not
// enough. It keeps the user's input whenever that is safe.
inline bool AiAvoidFreezeInput(const CCollision *pCol, vec2 Pos, vec2 Vel, CNetObj_PlayerInput *pInput, bool *pJumpToggle, bool bHooked)
{
	// Undo the previous tick's override if the game still carries it, so the
	// avoider never leaves a key stuck down.
	static bool s_ForcedDir = false;
	static int s_ForcedDirFrom = 0;
	static int s_ForcedDirTo = 0;
	static bool s_ForcedJump = false;
	static int s_ForcedJumpFrom = 0;
	if(s_ForcedDir && pInput->m_Direction == s_ForcedDirTo)
		pInput->m_Direction = s_ForcedDirFrom;
	if(s_ForcedJump && pInput->m_Jump == 1)
		pInput->m_Jump = s_ForcedJumpFrom;
	s_ForcedDir = false;
	s_ForcedJump = false;
	if(bHooked)
		return false;

	const int UserDir = pInput->m_Direction;
	const bool UserJump = (pInput->m_Jump & 1) != 0;
	const bool Grounded = pCol->IsOnGround(Pos, 28.0f);
	const int Horizon = 12;
	const int BeamWidth = 20;

	// Is the user's own input safe for the whole horizon? Then do nothing.
	{
		CAiAvoidSim Sim;
		Sim.m_Pos = Pos;
		Sim.m_Vel = Vel;
		Sim.m_Grounded = Grounded;
		Sim.m_JumpHeld = UserJump;
		bool bSafe = true;
		for(int i = 0; i < Horizon && bSafe; i++)
		{
			AiAvoidStep(pCol, &Sim, UserDir, UserJump);
			if(AiAtFreezeEdge(pCol, Sim.m_Pos))
				bSafe = false;
		}
		if(bSafe)
			return false;
	}

	std::vector<CAiPlanNode> vBeam;
	CAiPlanNode Root;
	Root.m_Pos = Pos;
	Root.m_Vel = Vel;
	Root.m_Grounded = Grounded;
	Root.m_JumpHeld = UserJump;
	Root.m_FirstDir = UserDir;
	Root.m_FirstJump = UserJump ? 1 : 0;
	Root.m_Cost = 0;
	Root.m_Dev = 0;
	vBeam.push_back(Root);

	static const int s_aDirs[3] = {0, -1, 1};
	for(int Depth = 0; Depth < Horizon; Depth++)
	{
		std::vector<CAiPlanNode> vNext;
		vNext.reserve(vBeam.size() * 6);
		for(const CAiPlanNode &Node : vBeam)
		{
			for(int Di = 0; Di < 3; Di++)
			{
				for(int Ji = 0; Ji < 2; Ji++)
				{
					const int Dir = s_aDirs[Di];
					const bool Jump = Ji != 0;
					CAiPlanNode Child = Node;
					CAiAvoidSim Sim;
					Sim.m_Pos = Node.m_Pos;
					Sim.m_Vel = Node.m_Vel;
					Sim.m_Grounded = Node.m_Grounded;
					Sim.m_JumpHeld = Node.m_JumpHeld;
					AiAvoidStep(pCol, &Sim, Dir, Jump);
					Child.m_Pos = Sim.m_Pos;
					Child.m_Vel = Sim.m_Vel;
					Child.m_Grounded = Sim.m_Grounded;
					Child.m_JumpHeld = Sim.m_JumpHeld;
					if(Depth == 0)
					{
						Child.m_FirstDir = Dir;
						Child.m_FirstJump = Jump ? 1 : 0;
					}
					if(AiAtFreezeEdge(pCol, Sim.m_Pos))
						Child.m_Cost += 100000 * (Horizon - Depth);
					if(Dir != UserDir)
						Child.m_Dev += Dir == 0 ? 1 : 3;
					if(Jump != UserJump)
						Child.m_Dev += 2;
					vNext.push_back(Child);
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
	if(BestDir == UserDir && BestJump == UserJump)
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
	return true;
}

#endif // CONF_PLATFORM_IOS

#endif
