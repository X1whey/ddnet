#ifndef GAME_CLIENT_AI_AVOID_H
#define GAME_CLIENT_AI_AVOID_H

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

// Simulates the tee with the user's input, except the first tick uses
// (Dir, Jump), and returns a penalty (bigger = hits freeze sooner).
inline int AiAvoidEval(const CCollision *pCol, vec2 Pos, vec2 Vel, bool Grounded, bool UserJump, int UserDir, int Dir, bool Jump)
{
	const int Horizon = 45;
	CAiAvoidSim Sim;
	Sim.m_Pos = Pos;
	Sim.m_Vel = Vel;
	Sim.m_Grounded = Grounded;
	Sim.m_JumpHeld = UserJump;
	int Penalty = 0;
	for(int i = 0; i < Horizon; i++)
	{
		const int d = i == 0 ? Dir : UserDir;
		const bool j = i == 0 ? Jump : UserJump;
		AiAvoidStep(pCol, &Sim, d, j);
		if(AiTouchesFreeze(pCol, Sim.m_Pos))
			Penalty += (Horizon - i) * 10;
	}
	return Penalty;
}

// Adjusts pInput to steer away from freeze tiles. Works together with the
// player's own input: nothing changes while the current input is safe, and only
// the tick that would walk into freeze is modified. Returns true when input was
// changed.
inline bool AiAvoidFreezeInput(const CCollision *pCol, vec2 Pos, vec2 Vel, CNetObj_PlayerInput *pInput, bool *pJumpToggle)
{
	const bool Grounded = pCol->IsOnGround(Pos, 28.0f);
	const int UserDir = pInput->m_Direction;
	const bool UserJump = (pInput->m_Jump & 1) != 0;
	const int BasePenalty = AiAvoidEval(pCol, Pos, Vel, Grounded, UserJump, UserDir, UserDir, UserJump);
	if(BasePenalty == 0)
		return false;

	int BestDir = UserDir;
	int BestJump = UserJump ? 1 : 0;
	// Cost breaks ties: keep the user's direction and avoid jumping.
	int BestCost = 1000000;
	const int aDirs[3] = {0, -1, 1};
	for(int Di = 0; Di < 3; Di++)
	{
		const int Dir = aDirs[Di];
		for(int Ji = 0; Ji < 2; Ji++)
		{
			const bool Jump = Ji != 0;
			if(Jump && UserJump)
				continue;
			if(Dir == UserDir && Jump == UserJump)
				continue;
			const int Pen = AiAvoidEval(pCol, Pos, Vel, Grounded, UserJump, UserDir, Dir, Jump);
			int Cost = Pen * 1000;
			if(Dir != UserDir)
				Cost += Dir == 0 ? 20 : 40;
			if(Jump != UserJump)
				Cost += 30;
			if(Cost < BestCost)
			{
				BestCost = Cost;
				BestDir = Dir;
				BestJump = Jump ? 1 : 0;
			}
		}
	}
	if(BestCost >= BasePenalty * 1000)
		return false;
	if(BestDir != UserDir)
		pInput->m_Direction = BestDir;
	if(BestJump && !UserJump)
	{
		// A jump only fires on the rising edge of the input.
		*pJumpToggle = !*pJumpToggle;
		pInput->m_Jump = *pJumpToggle ? 1 : 0;
	}
	return true;
}

#endif // CONF_PLATFORM_IOS

#endif
