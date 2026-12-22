#ifndef GAME_CLIENT_AI_AVOID_H
#define GAME_CLIENT_AI_AVOID_H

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

// Returns true when the tee hitbox is on or very close to a freeze tile.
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

inline bool AiAtFreezeEdge(const CCollision *pCol, vec2 Pos)
{
	if(AiNearLaser(Pos))
		return true;
	if(AiTouchesFreeze(pCol, Pos))
		return true;
	// One pixel lookahead on every side so the reaction happens right at the
	// border of the freeze zone instead of several tiles early.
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

// Direction (in x) away from the nearest freeze tile, so the escape moves out
// of the zone instead of just anywhere.
inline int AiFreezeAwayDir(const CCollision *pCol, vec2 Pos)
{
	int Sum = 0;
	for(int dy = -2; dy <= 2; dy++)
	{
		for(int dx = -2; dx <= 2; dx++)
		{
			const vec2 Tile = vec2((floorf(Pos.x / 32.0f) + dx) * 32.0f + 16.0f, (floorf(Pos.y / 32.0f) + dy) * 32.0f + 16.0f);
			if(!AiIsFreezeAt(pCol, Tile))
				continue;
			const float Dx = Pos.x - Tile.x;
			if(Dx > 4.0f)
				Sum++;
			else if(Dx < -4.0f)
				Sum--;
			if(fabsf(Pos.y - Tile.y) < 32.0f)
			{
				Sum += Dx > 0.0f ? 2 : (Dx < 0.0f ? -2 : 0);
			}
		}
	}
	for(const CAiLaser &L : AiLaserList())
	{
		const vec2 AB = L.m_To - L.m_From;
		const float Len2 = dot(AB, AB);
		float T = Len2 > 0.0001f ? dot(Pos - L.m_From, AB) / Len2 : 0.0f;
		if(T < 0.0f)
			T = 0.0f;
		else if(T > 1.0f)
			T = 1.0f;
		const vec2 Q = L.m_From + AB * T;
		if(distance(Pos, Q) < 64.0f)
		{
			const float Dx = Pos.x - Q.x;
			Sum += Dx >= 0.0f ? 3 : -3;
		}
	}
	return Sum > 0 ? 1 : (Sum < 0 ? -1 : 0);
}

// Runs the next tick with the user's input. Returns true only when that tick
// touches freeze: the whole reaction is decided on the very tick before the
// tee would enter the freeze zone, never earlier.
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

	// Where the tee ends up on the next tick if nothing is changed.
	CAiAvoidSim Next;
	Next.m_Pos = Pos;
	Next.m_Vel = Vel;
	Next.m_Grounded = pCol->IsOnGround(Pos, 28.0f);
	Next.m_JumpHeld = UserJump;
	AiAvoidStep(pCol, &Next, UserDir, UserJump);
	if(!AiAtFreezeEdge(pCol, Next.m_Pos))
		return false;

	// The next tick enters freeze. Try every input for this tick and pick the
	// one that leaves the freeze zone fastest with the smallest deviation.
	int BestCost = 1000000;
	int BestDir = UserDir;
	bool BestJump = UserJump;
	const int AwayDir = AiFreezeAwayDir(pCol, Pos);
	const int aDirs[3] = {0, -1, 1};
	for(int Di = 0; Di < 3; Di++)
	{
		for(int Ji = 0; Ji < 2; Ji++)
		{
			const int Dir = aDirs[Di];
			const bool Jump = Ji != 0;
			if(Jump && UserJump)
				continue;
			CAiAvoidSim Sim;
			Sim.m_Pos = Pos;
			Sim.m_Vel = Vel;
			Sim.m_Grounded = pCol->IsOnGround(Pos, 28.0f);
			Sim.m_JumpHeld = UserJump;
			// This tick uses the candidate, the next 8 ticks keep the user input.
			AiAvoidStep(pCol, &Sim, Dir, Jump);
			int FreezeTicks = 0;
			int FirstHit = 0;
			for(int i = 0; i < 9; i++)
			{
				if(i > 0)
					AiAvoidStep(pCol, &Sim, UserDir, UserJump);
				if(AiAtFreezeEdge(pCol, Sim.m_Pos))
				{
					FreezeTicks++;
					if(FirstHit == 0)
						FirstHit = i + 1;
				}
			}
			int Cost = FreezeTicks * 10000 + (FirstHit ? (10 - FirstHit) * 500 : 0);
			if(Dir != AwayDir && Dir != 0)
				Cost += 15;
			if(Dir != UserDir)
				Cost += Dir == 0 ? 30 : 60;
			if(Jump != UserJump)
				Cost += 40;
			if(Cost < BestCost)
			{
				BestCost = Cost;
				BestDir = Dir;
				BestJump = Jump;
			}
		}
	}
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
		// A jump only fires on the rising edge of the input.
		s_ForcedJump = true;
		s_ForcedJumpFrom = pInput->m_Jump;
		pInput->m_Jump = 1;
		*pJumpToggle = true;
	}
	return true;
}

#endif // CONF_PLATFORM_IOS

#endif
