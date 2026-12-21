#ifndef GAME_CLIENT_AI_AVOID_H
#define GAME_CLIENT_AI_AVOID_H

#include <base/vmath.h>
#include <generated/protocol.h>
#include <game/collision.h>
#include <game/mapitems.h>

#if defined(CONF_PLATFORM_IOS)

inline bool AiIsFreezeAt(const CCollision *pCol, vec2 Pos)
{
	const int Index = pCol->GetPureMapIndex(Pos.x, Pos.y);
	const int Tile = pCol->GetTileIndex(Index);
	const int Front = pCol->GetFrontTileIndex(Index);
	auto IsFreeze = [](int T) { return T == TILE_FREEZE || T == TILE_DFREEZE || T == TILE_LFREEZE; };
	return IsFreeze(Tile) || IsFreeze(Front);
}

inline int AiFreezePenalty(const CCollision *pCol, vec2 Pos, vec2 Vel, int Dir, bool Jump)
{
	vec2 P = Pos;
	vec2 V = Vel;
	int Penalty = 0;
	for(int i = 0; i < 24; i++)
	{
		const float Target = Dir * 10.0f;
		if(V.x < Target)
			V.x = std::min(V.x + 1.3f, Target);
		else if(V.x > Target)
			V.x = std::max(V.x - 1.3f, Target);
		if(Jump && i == 0)
			V.y = -10.0f;
		V.y += 0.5f;
		if(V.y > 12.0f)
			V.y = 12.0f;
		P += V;
		const bool bHit = AiIsFreezeAt(pCol, P) || AiIsFreezeAt(pCol, P + vec2(0.0f, -9.0f)) || AiIsFreezeAt(pCol, P + vec2(0.0f, 9.0f)) || AiIsFreezeAt(pCol, P + vec2(-7.0f, 0.0f)) || AiIsFreezeAt(pCol, P + vec2(7.0f, 0.0f));
		if(bHit)
			Penalty += (24 - i);
		if(Penalty > 100000)
			break;
	}
	return Penalty;
}

inline bool AiNearFreeze(const CCollision *pCol, vec2 Pos)
{
	for(int dy = -2; dy <= 2; dy++)
	{
		for(int dx = -3; dx <= 3; dx++)
		{
			if(AiIsFreezeAt(pCol, Pos + vec2(dx * 16.0f, dy * 16.0f)))
				return true;
		}
	}
	return false;
}

// Adjusts pInput to steer away from freeze tiles. Returns true when input was changed.
inline bool AiAvoidFreezeInput(const CCollision *pCol, vec2 Pos, vec2 Vel, CNetObj_PlayerInput *pInput, bool *pJumpToggle)
{
	static const int s_aDirs[7] = {0, 0, -1, 1, -1, 1, 0};
	static const bool s_aJump[7] = {false, true, false, false, true, true, false};
	const bool bCurJump = (pInput->m_Jump & 1) != 0;
	int BestPenalty = AiFreezePenalty(pCol, Pos, Vel, pInput->m_Direction, bCurJump);
	int BestDir = pInput->m_Direction;
	bool bBestJump = bCurJump;
	bool bChanged = false;
	for(int c = 0; c < 7; c++)
	{
		const int Pen = AiFreezePenalty(pCol, Pos, Vel, s_aDirs[c], s_aJump[c]);
		if(Pen < BestPenalty)
		{
			BestPenalty = Pen;
			BestDir = s_aDirs[c];
			bBestJump = s_aJump[c];
			bChanged = true;
		}
	}
	if(!bChanged)
		return false;
	pInput->m_Direction = BestDir;
	if(bBestJump)
	{
		*pJumpToggle = !*pJumpToggle;
		pInput->m_Jump = *pJumpToggle ? 1 : 0;
	}
	else
	{
		*pJumpToggle = false;
		pInput->m_Jump = 0;
	}
	return true;
}

#endif // CONF_PLATFORM_IOS

#endif
