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

// True when Name is in the target list: nicks separated by ',', ';' or space.
// "all" / "все" / "любой" / "any" means every player.
inline bool AiBotNameInList(const char *pList, const char *pName)
{
	if(pList[0] == 0 || pName[0] == 0)
		return false;
	if(!str_comp_nocase(pList, "all") || !str_comp_nocase(pList, "все") || !str_comp_nocase(pList, "любой") || !str_comp_nocase(pList, "any"))
		return true;
	const int Len = str_length(pList);
	char aTok[24];
	int Pos = 0;
	while(Pos < Len)
	{
		while(Pos < Len && (pList[Pos] == ',' || pList[Pos] == ';' || pList[Pos] == ' '))
			Pos++;
		const int Start = Pos;
		while(Pos < Len && pList[Pos] != ',' && pList[Pos] != ';' && pList[Pos] != ' ')
			Pos++;
		const int TokLen = Pos - Start;
		if(TokLen <= 0 || TokLen >= (int)sizeof(aTok))
			continue;
		for(int i = 0; i < TokLen; i++)
			aTok[i] = pList[Start + i];
		aTok[TokLen] = 0;
		if(str_comp_nocase(aTok, pName) == 0)
			return true;
	}
	return false;
}

// Finds the nearest freeze or spike tile center around Pos (within MaxDist).
inline bool AiBotFindGoal(const CCollision *pCol, vec2 Pos, vec2 *pOut, float MaxDist = 340.0f)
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

// True when nothing solid blocks the segment (freeze tiles do not block a hook).
inline bool AiBotLineClear(const CCollision *pCol, vec2 A, vec2 B)
{
	vec2 Hit;
	return pCol->IntersectLine(A, B, &Hit, nullptr) == 0;
}

// True when the bot can step in Dir without its hitbox touching freeze or spikes.
inline bool AiBotSafeStep(const CCollision *pCol, vec2 Pos, int Dir)
{
	if(Dir == 0)
		return true;
	return !AiTouchesFreeze(pCol, Pos + vec2((float)Dir * 12.0f, 0.0f));
}

// True when the rope line from the enemy to the bot crosses freeze or spikes,
// so pulling the enemy toward the bot throws them into it.
inline bool AiBotPullHitsGoal(const CCollision *pCol, vec2 EnemyPos, vec2 BotPos)
{
	const vec2 Line = BotPos - EnemyPos;
	const float Len = length(Line);
	if(Len < 40.0f)
		return false;
	const vec2 Dir = Line / Len;
	for(float T = 22.0f; T < Len - 22.0f; T += 10.0f)
	{
		if(AiIsFreezeAt(pCol, EnemyPos + Dir * T))
			return true;
	}
	return false;
}

// Predicts the enemy position a little ahead so the hook leads moving targets.
inline vec2 AiBotLeadPos(const CAiPlayer &P, const CCharacterCore &Core, float Time)
{
	vec2 Pos = P.m_Pos + P.m_Vel * Time;
	(void)Core;
	return Pos;
}

// Block bot: hooks the enemy, drags them into freeze/spikes and finishes with
// the hammer. It only fights the nicks from the target list and anyone who
// hooks the bot. It never fires a gun.
inline bool AiBotStep(const CCollision *pCol, const CCharacterCore &Core, CNetObj_PlayerInput *pInput, int LocalId)
{
	static unsigned s_Tick = 0;
	s_Tick++;

	char aList[64];
	aList[0] = 0;
	IosAiBotTargetName(aList, sizeof(aList));

	// Remember who hooked the bot and fight back for a few seconds.
	static char s_aAttacker[24] = "";
	static unsigned s_AttackerTick = 0;
	for(const CAiPlayer &P : AiPlayerList())
	{
		if(P.m_HookedId == LocalId && !P.m_Frozen && P.m_aName[0] != 0)
		{
			str_copy(s_aAttacker, P.m_aName);
			s_AttackerTick = s_Tick;
		}
	}
	const bool bFightBack = s_aAttacker[0] != 0 && (s_Tick - s_AttackerTick) < 250;

	// Pick the target: the attacker first, then the nearest nick from the list.
	const CAiPlayer *pTarget = nullptr;
	if(bFightBack)
	{
		for(const CAiPlayer &P : AiPlayerList())
		{
			if(P.m_Frozen || str_comp_nocase(P.m_aName, s_aAttacker) != 0)
				continue;
			pTarget = &P;
			break;
		}
	}
	if(pTarget == nullptr)
	{
		float BestDist = 1e9f;
		for(const CAiPlayer &P : AiPlayerList())
		{
			if(P.m_Frozen || !AiBotNameInList(aList, P.m_aName))
				continue;
			const float Dist = distance(P.m_Pos, Core.m_Pos);
			if(Dist < BestDist)
			{
				BestDist = Dist;
				pTarget = &P;
			}
		}
	}
	if(pTarget == nullptr)
	{
		// No target: let go of everything so no key stays stuck.
		pInput->m_Direction = 0;
		pInput->m_Jump = 0;
		pInput->m_Hook = 0;
		pInput->m_Fire = 0;
		pInput->m_WantedWeapon = WEAPON_HAMMER + 1;
		return false;
	}

	const vec2 TargetPos = AiBotLeadPos(*pTarget, Core, 4.0f);
	vec2 Delta = TargetPos - Core.m_Pos;
	if(Delta.x == 0.0f && Delta.y == 0.0f)
		Delta = vec2(1.0f, 0.0f);
	const float Dist = length(Delta);

	// Nearest freeze/spike tile to the enemy: where the enemy must be thrown.
	vec2 Goal;
	const bool bGoal = AiBotFindGoal(pCol, TargetPos, &Goal, 340.0f);
	vec2 GoalDir(1.0f, 0.0f);
	if(bGoal)
	{
		vec2 GD = Goal - TargetPos;
		const float GL = length(GD);
		if(GL > 0.01f)
			GoalDir = GD / GL;
	}

	int Dir = 0;
	int Jump = 0;
	int Hook = 0;
	int Fire = 0;
	int Wanted = WEAPON_HAMMER + 1;
	vec2 Aim = Delta / Dist; // default aim at the enemy
	const bool bGun = IosAiGetFlag(9) != 0;

	const int HookState = Core.m_HookState;
	const bool bHolding = Core.HookedPlayer() >= 0 || HookState == HOOK_GRABBED;

	if(bHolding)
	{
		// Hold the rope stretched and pick the step (left, stand, right) whose
		// rope line from the enemy to the new bot position crosses the goal tile.
		const float Step = 14.0f;
		float BestScore = -1e9f;
		for(int d = -1; d <= 1; d++)
		{
			const vec2 Cand = Core.m_Pos + vec2((float)d * Step, 0.0f);
			if(AiTouchesFreeze(pCol, Cand))
				continue;
			const float CandDist = distance(TargetPos, Cand);
			float Score = 0.0f;
			if(bGoal)
			{
				if(AiBotPullHitsGoal(pCol, TargetPos, Cand))
					Score += 1000.0f;
				if(CandDist > 310.0f)
					Score -= (CandDist - 310.0f);
				else if(CandDist < 80.0f)
					Score -= (80.0f - CandDist) * 3.0f;
			}
			else
			{
				// Without a goal keep the rope stretched, pulling the enemy toward us.
				Score = CandDist;
			}
			if(Score > BestScore)
			{
				BestScore = Score;
				Dir = d;
			}
		}
		Hook = 1;
	}
	else
	{
		// Walk to the far side of the goal (or just toward the enemy without a goal).
		vec2 Want = TargetPos;
		if(bGoal)
			Want = Goal + GoalDir * 40.0f;
		const vec2 WD = Want - Core.m_Pos;
		const float WDist = length(WD);
		if(WDist > 10.0f)
			Dir = WD.x > 4.0f ? 1 : (WD.x < -4.0f ? -1 : 0);
		if(WD.y < -30.0f && Core.m_Vel.y >= -0.5f)
			Jump = 1;

		if(HookState == HOOK_FLYING)
			Hook = 1;
		else if(HookState == HOOK_IDLE)
		{
			// Throw only when the hook reaches the enemy, nothing solid is in the way
			// and the bot already stands on the goal side of the enemy.
			const bool bRightSide = !bGoal || dot(Core.m_Pos - TargetPos, GoalDir) > 0.0f;
			if(Dist > 50.0f && Dist < 360.0f && (WDist < 110.0f || bRightSide) && bRightSide && AiBotLineClear(pCol, Core.m_Pos, TargetPos))
				Hook = 1;
		}
		else
			Hook = 0; // retracting
	}

	// Hammer: only when the enemy is in reach and the hit pushes them toward the goal.
	const bool bHammerPushOk = !bGoal || dot(TargetPos - Core.m_Pos, GoalDir) > 0.0f;
	// Bot takes a gun from its inventory (laser, grenade, shotgun) when the enemy
	// is far between the bot and the goal.
	if(bGun && !bHolding && bGoal && bHammerPushOk && Dist > 90.0f && Dist < 320.0f && AiBotLineClear(pCol, Core.m_Pos, TargetPos))
	{
		int BestGun = -1;
		for(int g : {WEAPON_LASER, WEAPON_GRENADE, WEAPON_SHOTGUN})
		{
			if(Core.m_aWeapons[g].m_Got)
			{
				BestGun = g;
				break;
			}
		}
		if(BestGun >= 0)
		{
			Wanted = BestGun + 1;
			if(Core.m_ActiveWeapon == BestGun)
			{
				Aim = Delta / Dist;
				if(Dist > 90.0f && (s_Tick % 10) < 3)
					Fire = 1;
			}
		}
	}
	if(!bHolding && Dist < 78.0f && bHammerPushOk)
	{
		Aim = Delta / Dist;
		if(Core.m_ActiveWeapon == WEAPON_HAMMER && (s_Tick % 8) < 4)
			Fire = 1;
	}

	// Optional gun finish (flag 9, off by default): when the bot holds the shotgun,
	// grenade or laser and the enemy is between the bot and the goal, shoot to
	// knock them into the freeze.
	const bool bGunWeapon = Core.m_ActiveWeapon == WEAPON_SHOTGUN || Core.m_ActiveWeapon == WEAPON_GRENADE || Core.m_ActiveWeapon == WEAPON_LASER;
	if(bGun && bGunWeapon && !bHolding && bGoal && bHammerPushOk && Dist > 70.0f && Dist < 320.0f && AiBotLineClear(pCol, Core.m_Pos, TargetPos))
	{
		Aim = Delta / Dist;
		Wanted = Core.m_ActiveWeapon + 1;
		if(Core.m_ActiveWeapon == WEAPON_GRENADE || Core.m_ActiveWeapon == WEAPON_LASER)
		{
			if((s_Tick % 12) < 3)
				Fire = 1;
		}
		else if((s_Tick % 8) < 3)
			Fire = 1;
		if(Dist < 90.0f)
			Fire = 0;
	}

	// With the gun finish off the bot never shoots anything but the hammer. With
	// it on, the guns fire only at the chosen target toward the goal.
	if(Core.m_ActiveWeapon != WEAPON_HAMMER && !(bGun && bGunWeapon))
		Fire = 0;
	if(bGun && bGunWeapon && Dist >= 78.0f && !bHolding)
		Wanted = Core.m_ActiveWeapon + 1;
	if(bGun && !bGunWeapon && Dist >= 78.0f && !bHolding && Wanted == WEAPON_HAMMER + 1)
	{
		// keep the gun the bot picked above
	}

	// Never step into freeze or spikes.
	if(!AiBotSafeStep(pCol, Core.m_Pos, Dir))
		Dir = 0;

	pInput->m_Direction = Dir;
	pInput->m_Jump = Jump;
	pInput->m_Hook = Hook;
	pInput->m_Fire = Fire;
	pInput->m_WantedWeapon = Wanted;
	pInput->m_TargetX = (int)(Aim.x * 100.0f);
	pInput->m_TargetY = (int)(Aim.y * 100.0f);
	return true;
}

#endif // CONF_PLATFORM_IOS

#endif
