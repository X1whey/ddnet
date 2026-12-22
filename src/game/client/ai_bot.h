#ifndef GAME_CLIENT_AI_BOT_H
#define GAME_CLIENT_AI_BOT_H

#include <cmath>
#include <cstring>
#include <base/str.h>
#include <base/vmath.h>
#include <generated/protocol.h>
#include <game/collision.h>
#include <game/gamecore.h>
#include <game/client/ai_avoid.h>

#if defined(CONF_PLATFORM_IOS)

extern "C" void IosAiBotTargetName(char *pBuf, int Size);

// Finds the nearest freeze tile center around Pos (within MaxDist).
inline bool AiBotFindFreeze(const CCollision *pCol, vec2 Pos, vec2 *pOut, float MaxDist = 220.0f)
{
	bool Found = false;
	float Best = MaxDist * MaxDist;
	const int Tiles = (int)(MaxDist / 32.0f) + 1;
	const int CX = (int)(Pos.x / 32.0f);
	const int CY = (int)(Pos.y / 32.0f);
	for(int dy = -Tiles; dy <= Tiles; dy++)
	{
		for(int dx = -Tiles; dx <= Tiles; dx++)
		{
			const vec2 Center((float)(CX + dx) * 32.0f + 16.0f, (float)(CY + dy) * 32.0f + 16.0f);
			if(!AiIsFreezeAt(pCol, Center))
				continue;
			const vec2 Diff = Center - Pos;
			const float Dist2 = dot(Diff, Diff);
			if(Dist2 < Best)
			{
				Best = Dist2;
				*pOut = Center;
				Found = true;
			}
		}
	}
	return Found;
}

// Simple PvP bot: steers toward the chosen enemy (by nick or the nearest one),
// hooks the enemy, hammers at close range, fires the weapon and tries to drag a
// hooked enemy into freeze. Works on top of the input; the freeze avoider still
// runs after it.
inline bool AiBotStep(const CCollision *pCol, const CCharacterCore &Core, CNetObj_PlayerInput *pInput, bool bDummy)
{
	static unsigned s_Tick = 0;
	s_Tick++;

	const int PrevDir = pInput->m_Direction;
	const int PrevJump = pInput->m_Jump;
	const int PrevHook = pInput->m_Hook;
	(void)PrevDir;

	char aName[32];
	aName[0] = 0;
	IosAiBotTargetName(aName, sizeof(aName));
	const bool bByName = aName[0] != 0;

	// Pick target: the chosen nick, otherwise the nearest enemy.
	const CAiPlayer *pTarget = nullptr;
	float BestDist = 1e9f;
	for(const CAiPlayer &P : AiPlayerList())
	{
		if(P.m_Frozen)
			continue;
		if(bByName && str_comp_nocase(P.m_aName, aName) != 0)
			continue;
		const float Dist = distance(P.m_Pos, Core.m_Pos);
		if(Dist < BestDist)
		{
			BestDist = Dist;
			pTarget = &P;
		}
	}
	if(pTarget == nullptr)
	{
		pInput->m_Hook = 0;
		pInput->m_Fire = 0;
		return false;
	}

	const vec2 TargetPos = pTarget->m_Pos + pTarget->m_Vel * 1.0f;
	vec2 Delta = TargetPos - Core.m_Pos;
	if(Delta.x == 0.0f && Delta.y == 0.0f)
		Delta = vec2(1.0f, 0.0f);
	const float Dist = length(Delta);
	const vec2 Aim = Delta / Dist;

	const bool bHookedPlayer = Core.HookedPlayer() >= 0;
		int Dir = pInput->m_Direction;
	int Jump = pInput->m_Jump;

	// Direction control.
	if(bHookedPlayer)
	{
		// We hold the enemy: drag them toward the nearest freeze tile,
		// otherwise pull them toward us.
		vec2 Freeze;
		if(AiBotFindFreeze(pCol, TargetPos, &Freeze, 220.0f))
		{
			if(Freeze.x > Core.m_Pos.x + 10.0f)
				Dir = 1;
			else if(Freeze.x < Core.m_Pos.x - 10.0f)
				Dir = -1;
			else
				Dir = 0;
		}
		else
		{
			Dir = Delta.x > 8.0f ? 1 : (Delta.x < -8.0f ? -1 : 0);
		}
	}
	else
	{
		if(Dist > 34.0f)
			Dir = Delta.x > 6.0f ? 1 : (Delta.x < -6.0f ? -1 : 0);
		else
			Dir = 0;
		// Jump if the enemy is higher.
		if(Delta.y < -36.0f && Core.m_Vel.y >= -0.5f)
			Jump = 1;
	}

	// Hook the enemy when in range.
	int Hook = pInput->m_Hook;
	if(Core.m_HookState == HOOK_IDLE && Dist > 40.0f && Dist < 360.0f)
	{
		Hook = 1;
	}
	else if(Core.m_HookState == HOOK_FLYING || Core.m_HookState == HOOK_GRABBED)
	{
		Hook = 1;
	}
	else if(Core.m_HookState == HOOK_RETRACTED || Core.m_HookState == HOOK_RETRACT_START || Core.m_HookState == HOOK_RETRACT_END)
	{
		Hook = 0;
	}

	// Weapons: hammer at close range, shoot at medium range.
	int Fire = 0;
	int Wanted = pInput->m_WantedWeapon;
	if(Dist < 88.0f)
	{
		Wanted = WEAPON_HAMMER + 1;
		if(Core.m_ActiveWeapon == WEAPON_HAMMER && (s_Tick % 6) < 4)
			Fire = 1;
	}
	else if(Core.m_ActiveWeapon != WEAPON_HAMMER)
	{
		if((s_Tick % 8) < 3)
			Fire = 1;
	}

	pInput->m_Direction = Dir;
	pInput->m_Jump = Jump;
	pInput->m_Hook = Hook;
	pInput->m_Fire = Fire;
	pInput->m_WantedWeapon = Wanted;
	pInput->m_TargetX = (int)(Aim.x * 100.0f);
	pInput->m_TargetY = (int)(Aim.y * 100.0f);
	(void)PrevJump;
	(void)PrevHook;
	(void)bDummy;
	return true;
}

#endif // CONF_PLATFORM_IOS

#endif
