#ifndef GAME_CLIENT_AI_BOT_H
#define GAME_CLIENT_AI_BOT_H

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#include <base/str.h>
#include <base/vmath.h>
#include <generated/protocol.h>
#include <game/collision.h>
#include <game/gamecore.h>
#include <game/client/ai_avoid.h>
#include <game/client/prediction/gameworld.h>
#include <game/client/prediction/entities/character.h>

#if defined(CONF_PLATFORM_IOS)

extern "C" void IosAiBotTargetName(char *pBuf, int Size);

// True when Name is in the target list: nicks separated by ',', ';' or space.
// "all" / "все" / "любой" / "any" means every player.
inline bool AiBotNameInList(const char *pList, const char *pName)
{
	if(pName[0] == 0)
		return false;
	// Empty list means every enemy, "none" means nobody.
	if(pList[0] == 0)
		return true;
	if(!str_comp_nocase(pList, "none") || !str_comp_nocase(pList, "никто") || !str_comp_nocase(pList, "нет") || !str_comp_nocase(pList, "off") || !str_comp_nocase(pList, "стоп"))
		return false;
	if(!str_comp_nocase(pList, "all") || !str_comp_nocase(pList, "все") || !str_comp_nocase(pList, "всех") || !str_comp_nocase(pList, "любой") || !str_comp_nocase(pList, "any") || !str_comp_nocase(pList, "everyone") || !str_comp_nocase(pList, "war") || !str_comp_nocase(pList, "ffa") || !str_comp_nocase(pList, "team") || !str_comp_nocase(pList, "команда") || !str_comp_nocase(pList, "тим") || !str_comp_nocase(pList, "враги") || !str_comp_nocase(pList, "enemies"))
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

// ---- bot planner ----------------------------------------------------------
// A small copy of the tee physics: the bot (position, velocity, hook) and the
// target (position, velocity). A hammer hit pushes the target away from the
// bot, a hook holds the target on the rope. The planner runs input sequences
// through it and keeps the one that puts the target deepest into freeze while
// the bot stays out of it.

struct CAiBotSim
{
	vec2 m_Pos;
	vec2 m_Vel;
	bool m_Grounded;
	bool m_JumpHeld;
	// 0 idle, 1 flying, 2 holding the target
	int m_HookState;
	vec2 m_HookPos;
	vec2 m_HookDir;
	vec2 m_EnemyPos;
	vec2 m_EnemyVel;
	int m_HammerCd;
	int m_HammerHits;
	int m_HookHits;
	int m_Tick;
};

inline void AiBotSimStep(const CCollision *pCol, CAiBotSim *pS, int Dir, bool Jump, bool Hook, vec2 Aim, bool Fire)
{
	if(pS->m_HammerCd > 0)
		pS->m_HammerCd--;
	bool Grounded = pCol->IsOnGround(pS->m_Pos, 28.0f);
	if(pS->m_HookState == 1 || pS->m_HookState == 2)
	{
		// keep holding the rope while the hook button is down
		if(!Hook)
		{
			pS->m_HookState = 0;
			pS->m_HookPos = pS->m_Pos;
		}
	}
	else if(Hook)
	{
		pS->m_HookState = 1;
		pS->m_HookPos = pS->m_Pos + Aim * 42.0f;
		pS->m_HookDir = Aim;
	}
	pS->m_Vel.y += 0.5f;
	const float MaxSpeed = Grounded ? 10.0f : 5.0f;
	const float Accel = Grounded ? 2.0f : 1.5f;
	const float Friction = Grounded ? 0.5f : 0.95f;
	if(Jump && !pS->m_JumpHeld && Grounded)
		pS->m_Vel.y -= 13.2f;
	pS->m_JumpHeld = Jump;
	if(Dir < 0)
	{
		pS->m_Vel.x -= Accel;
		if(pS->m_Vel.x < -MaxSpeed)
			pS->m_Vel.x = -MaxSpeed;
	}
	else if(Dir > 0)
	{
		pS->m_Vel.x += Accel;
		if(pS->m_Vel.x > MaxSpeed)
			pS->m_Vel.x = MaxSpeed;
	}
	else
		pS->m_Vel.x *= Friction;

	if(pS->m_HookState == 1)
	{
		const vec2 Old = pS->m_HookPos;
		vec2 New = Old + pS->m_HookDir * 80.0f;
		if(distance(pS->m_Pos, New) > 380.0f)
		{
			pS->m_HookState = 0;
			pS->m_HookPos = pS->m_Pos;
		}
		else
		{
			vec2 HitPos;
			const bool bWall = pCol->IntersectLine(Old, New, &HitPos, nullptr) != 0;
			if(AiPointSegmentDist(pS->m_EnemyPos, Old, New) < 24.0f)
			{
				pS->m_HookState = 2;
				pS->m_HookPos = pS->m_EnemyPos;
				pS->m_HookHits++;
			}
			else if(bWall || pCol->IsSolid(New.x, New.y))
			{
				// Hooking a wall wastes the hook: punish it in the score.
				pS->m_HookHits--;
				pS->m_HookState = 0;
				pS->m_HookPos = pS->m_Pos;
			}
			else
				pS->m_HookPos = New;
		}
	}
	if(pS->m_HookState == 2)
	{
		const float RopeLen = distance(pS->m_HookPos, pS->m_Pos);
		if(RopeLen > 420.0f || distance(pS->m_HookPos, pS->m_EnemyPos) > 90.0f)
		{
			pS->m_HookState = 0;
			pS->m_HookPos = pS->m_Pos;
		}
		else if(RopeLen > 46.0f)
		{
			const vec2 N = normalize(pS->m_HookPos - pS->m_Pos);
			vec2 HookVel = N * 3.0f;
			if(HookVel.y > 0)
				HookVel.y *= 0.3f;
			if((HookVel.x < 0 && Dir < 0) || (HookVel.x > 0 && Dir > 0))
				HookVel.x *= 0.95f;
			else
				HookVel.x *= 0.75f;
			const vec2 NewVel = pS->m_Vel + HookVel;
			const float NewLen = length(NewVel);
			if(NewLen < 15.0f || NewLen < length(pS->m_Vel))
				pS->m_Vel = NewVel;
		}
	}
	bool bNewGrounded = false;
	pCol->MoveBox(&pS->m_Pos, &pS->m_Vel, vec2(28.0f, 28.0f), vec2(0.0f, 0.0f), &bNewGrounded);
	pS->m_Grounded = bNewGrounded;

	// The target: pulled toward the bot on the rope, pushed by the hammer.
	pS->m_EnemyVel.y += 0.5f;
	const bool bEnemyGround = pCol->IsOnGround(pS->m_EnemyPos, 28.0f);
	if(pS->m_HookState == 2)
	{
		const float RopeLen = distance(pS->m_Pos, pS->m_EnemyPos);
		if(RopeLen > 46.0f)
		{
			vec2 Pull = normalize(pS->m_Pos - pS->m_EnemyPos) * 3.0f;
			if(Pull.y > 0)
				Pull.y *= 0.3f;
			const vec2 NewVel = pS->m_EnemyVel + Pull;
			if(length(NewVel) < 15.0f || length(NewVel) < length(pS->m_EnemyVel))
				pS->m_EnemyVel = NewVel;
		}
		pS->m_HookPos = pS->m_EnemyPos;
	}
	if(bEnemyGround)
		pS->m_EnemyVel.x *= 0.5f;
	else
		pS->m_EnemyVel.x *= 0.95f;
	if(Fire && pS->m_HammerCd == 0 && distance(pS->m_Pos + Aim * 21.0f, pS->m_EnemyPos) < 42.0f)
	{
		const vec2 Push = normalize(pS->m_EnemyPos - pS->m_Pos);
		pS->m_EnemyVel += Push * 9.0f + vec2(0.0f, -4.0f);
		pS->m_HammerCd = 16;
		pS->m_HammerHits++;
	}
	bool bEnemyNewGround = false;
	pCol->MoveBox(&pS->m_EnemyPos, &pS->m_EnemyVel, vec2(28.0f, 28.0f), vec2(0.0f, 0.0f), &bEnemyNewGround);
	pS->m_Tick++;
}

// Full world prediction: copy the live predicted world, marionette every
// character with its last input and tick real physics forward. Returns enemy
// positions for ticks 0..MaxTicks.
inline int AiBotPredictEnemy(CGameWorld *pWorld, int LocalId, vec2 EnemyPos, vec2 *pOut, int MaxTicks)
{
	if(pWorld == nullptr || MaxTicks < 1)
		return 0;
	static CGameWorld s_World;
	s_World.CopyWorld(pWorld);
	int EnemyId = -1;
	float Best = 1e9f;
	for(int c = 0; c < MAX_CLIENTS; c++)
	{
		CCharacter *pChar = s_World.GetCharacterById(c);
		if(pChar == nullptr || c == LocalId)
			continue;
		const float D = distance(pChar->Core()->m_Pos, EnemyPos);
		if(D < Best)
		{
			Best = D;
			EnemyId = c;
		}
	}
	if(EnemyId < 0)
		return 0;
	CCharacter *pEnemy = s_World.GetCharacterById(EnemyId);
	pOut[0] = pEnemy->Core()->m_Pos;
	const int StartTick = s_World.GameTick();
	for(int t = 1; t <= MaxTicks; t++)
	{
		for(int c = 0; c < MAX_CLIENTS; c++)
		{
			CCharacter *pChar = s_World.GetCharacterById(c);
			if(pChar == nullptr)
				continue;
			CNetObj_PlayerInput Inp = pChar->Core()->m_Input;
			pChar->OnDirectInput(&Inp);
		}
		s_World.m_GameTick = StartTick + t;
		for(int c = 0; c < MAX_CLIENTS; c++)
		{
			CCharacter *pChar = s_World.GetCharacterById(c);
			if(pChar == nullptr)
				continue;
			CNetObj_PlayerInput Inp = pChar->Core()->m_Input;
			pChar->OnPredictedInput(&Inp);
		}
		s_World.Tick();
		pEnemy = s_World.GetCharacterById(EnemyId);
		if(pEnemy == nullptr)
			return t - 1;
		pOut[t] = pEnemy->Core()->m_Pos;
	}
	return MaxTicks;
}

// Tile grid search for the next step toward To. Returns the center of the
// next free cell, so the planner can walk around walls and ledges.
inline bool AiBotNextWaypoint(const CCollision *pCol, vec2 From, vec2 To, vec2 *pOut)
{
	const int W = pCol->GetWidth();
	const int H = pCol->GetHeight();
	if(W <= 0 || H <= 0 || W * H > 250000)
		return false;
	const int SX = std::clamp((int)(From.x / 32.0f), 0, W - 1);
	const int SY = std::clamp((int)(From.y / 32.0f), 0, H - 1);
	const int TX = std::clamp((int)(To.x / 32.0f), 0, W - 1);
	const int TY = std::clamp((int)(To.y / 32.0f), 0, H - 1);
	if(SX == TX && SY == TY)
		return false;
	auto FreeCell = [&](int X, int Y) {
		if(X < 0 || Y < 0 || X >= W || Y >= H)
			return false;
		const int PX = X * 32 + 16;
		const int PY = Y * 32 + 16;
		if(pCol->IsSolid(PX, PY) || pCol->IsSolid(PX, PY - 12))
			return false;
		if(pCol->IsSolid(PX - 12, PY) || pCol->IsSolid(PX + 12, PY))
			return false;
		return true;
	};
	static std::vector<int> s_Parent;
	s_Parent.assign(W * H, -1);
	const int Start = SY * W + SX;
	const int Goal = TY * W + TX;
	s_Parent[Start] = Start;
	std::vector<int> vQueue;
	vQueue.reserve(1024);
	vQueue.push_back(Start);
	static const int s_aDX[4] = {1, -1, 0, 0};
	static const int s_aDY[4] = {0, 0, 1, -1};
	bool bFound = false;
	for(size_t Head = 0; Head < vQueue.size() && Head < 6000 && !bFound; Head++)
	{
		const int Cur = vQueue[Head];
		const int CX = Cur % W;
		const int CY = Cur / W;
		for(int i = 0; i < 4; i++)
		{
			const int NX = CX + s_aDX[i];
			const int NY = CY + s_aDY[i];
			if(NX < 0 || NY < 0 || NX >= W || NY >= H)
				continue;
			const int Idx = NY * W + NX;
			if(s_Parent[Idx] != -1)
				continue;
			if(!FreeCell(NX, NY))
				continue;
			s_Parent[Idx] = Cur;
			if(Idx == Goal)
			{
				bFound = true;
				break;
			}
			vQueue.push_back(Idx);
		}
	}
	int Target = -1;
	if(bFound)
		Target = Goal;
	else
	{
		// Goal cell can be inside a solid tile; use the closest reached cell.
		float BestD = 1e9f;
		for(int Idx : vQueue)
		{
			const vec2 P((float)(Idx % W) * 32.0f + 16.0f, (float)(Idx / W) * 32.0f + 16.0f);
			const float D = distance(P, To);
			if(D < BestD)
			{
				BestD = D;
				Target = Idx;
			}
		}
	}
	if(Target < 0 || Target == Start || s_Parent[Target] == -1)
		return false;
	int Step = Target;
	while(s_Parent[Step] != Start && s_Parent[Step] != Step && s_Parent[Step] != -1)
		Step = s_Parent[Step];
	if(s_Parent[Step] != Start)
		return false;
	*pOut = vec2((float)(Step % W) * 32.0f + 16.0f, (float)(Step / W) * 32.0f + 16.0f);
	return true;
}

inline float AiBotSimScore(const CCollision *pCol, const CAiBotSim &S, vec2 Goal, bool bGoal, vec2 NavPos, bool bNav)
{
	float Score = 0.0f;
	if(AiTouchesFreeze(pCol, S.m_Pos))
		Score -= 400000.0f;
	if(AiTouchesFreeze(pCol, S.m_EnemyPos))
		Score += 400000.0f;
	if(bGoal)
	{
		Score -= distance(S.m_EnemyPos, Goal) * 4.0f;
		Score -= distance(S.m_Pos, Goal) * 0.3f;
		if(AiBotPullHitsGoal(pCol, S.m_EnemyPos, S.m_Pos))
			Score += 700.0f;
		const vec2 GD = normalize(Goal - S.m_EnemyPos);
		const vec2 Push = normalize(S.m_EnemyPos - S.m_Pos);
		if(dot(GD, Push) > 0.3f)
			Score += 150.0f;
	}
	else
	{
		Score += S.m_HookHits * 40.0f;
	}
	const float Dist = distance(S.m_Pos, S.m_EnemyPos);
	// Approach until the hammer can reach, then hold that spacing instead
	// of walking into the enemy. When a wall is in the way, walk to the
	// pathfinder waypoint first.
	if(bNav && Dist > 70.0f)
		Score -= distance(S.m_Pos, NavPos) * 2.2f;
	else if(Dist > 56.0f)
		Score -= (Dist - 56.0f) * 1.8f;
	if(Dist < 40.0f)
		Score -= (40.0f - Dist) * 14.0f;
	if(Dist <= 62.0f && Dist >= 42.0f)
		Score += 120.0f;
	Score += S.m_HammerHits * 320.0f;
	return Score;
}

struct CAiBotPlanNode
{
	CAiBotSim m_Sim;
	int m_FirstDir;
	int m_FirstJump;
	int m_FirstHook;
	vec2 m_FirstAim;
	float m_Score;
};

// Runs input sequences through the bot physics. The best first action wins.
inline bool AiBotSearch(const CCollision *pCol, const CAiBotSim &Base, vec2 Goal, bool bGoal, vec2 NavPos, bool bNav, int Horizon, int BeamWidth, CAiBotPlanNode &Best)
{
	static const int s_aDirs[3] = {-1, 0, 1};
	std::vector<CAiBotPlanNode> vBeam;
	CAiBotPlanNode Root;
	Root.m_Sim = Base;
	Root.m_FirstDir = 0;
	Root.m_FirstJump = 0;
	Root.m_FirstHook = 0;
	Root.m_FirstAim = vec2(0.0f, 0.0f);
	Root.m_Score = -1e12f;
	vBeam.push_back(Root);
	for(int Depth = 0; Depth < Horizon; Depth++)
	{
		std::vector<CAiBotPlanNode> vNext;
		vNext.reserve(vBeam.size() * 12);
		for(const CAiBotPlanNode &Node : vBeam)
		{
			const bool bRope = Node.m_Sim.m_HookState == 2;
			for(int Di = 0; Di < 3; Di++)
			{
				for(int Ji = 0; Ji < 2; Ji++)
				{
					for(int Hi = 0; Hi < 2; Hi++)
					{
						if(bRope && Hi == 0)
							continue;
						const int Dir = s_aDirs[Di];
						const bool Jump = Ji != 0;
						const bool Hook = Hi != 0;
						CAiBotPlanNode Child = Node;
						const float HookTicks = distance(Node.m_Sim.m_Pos, Node.m_Sim.m_EnemyPos) / 70.0f;
						const float Lead = HookTicks < 1.0f ? 1.0f : (HookTicks > 9.0f ? 9.0f : HookTicks);
						const vec2 Aim = normalize(Node.m_Sim.m_EnemyPos + Node.m_Sim.m_EnemyVel * Lead - Node.m_Sim.m_Pos + vec2(0.001f, 0.0f));
						const bool bFire = distance(Node.m_Sim.m_Pos + Aim * 21.0f, Node.m_Sim.m_EnemyPos) < 42.0f;
						AiBotSimStep(pCol, &Child.m_Sim, Dir, Jump, Hook, Aim, bFire);
						if(Depth == 0)
						{
							Child.m_FirstDir = Dir;
							Child.m_FirstJump = Jump ? 1 : 0;
							Child.m_FirstHook = Hook ? 1 : 0;
							Child.m_FirstAim = Aim;
						}
						Child.m_Score = AiBotSimScore(pCol, Child.m_Sim, Goal, bGoal, NavPos, bNav);
						// Prefer plans that finish the job earlier.
						Child.m_Score -= (float)Depth * 2.0f;
						vNext.push_back(Child);
					}
				}
			}
		}
		std::sort(vNext.begin(), vNext.end(), [](const CAiBotPlanNode &A, const CAiBotPlanNode &B) { return A.m_Score > B.m_Score; });
		if((int)vNext.size() > BeamWidth)
			vNext.resize(BeamWidth);
		vBeam.swap(vNext);
	}
	if(vBeam.empty())
		return false;
	Best = vBeam.front();
	return true;
}

// Block bot: plans hook, drag and hammer hits in simulation and only fights
// the nicks from the target list or anyone who hooked the bot.
inline bool AiBotStep(const CCollision *pCol, const CCharacterCore &Core, CNetObj_PlayerInput *pInput, int LocalId, CGameWorld *pWorld = nullptr)
{
	static unsigned s_Tick = 0;
	s_Tick++;

	char aList[64];
	aList[0] = 0;
	IosAiBotTargetName(aList, sizeof(aList));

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
		pInput->m_Direction = 0;
		pInput->m_Jump = 0;
		pInput->m_Hook = 0;
		pInput->m_Fire = 0;
		pInput->m_WantedWeapon = WEAPON_HAMMER + 1;
		return false;
	}

	const vec2 TargetPos = pTarget->m_Pos;
	vec2 Goal;
	const bool bGoal = AiBotFindGoal(pCol, TargetPos, &Goal, 340.0f);

	CAiBotSim Base;
	Base.m_Pos = Core.m_Pos;
	Base.m_Vel = Core.m_Vel;
	Base.m_Grounded = pCol->IsOnGround(Core.m_Pos, 28.0f);
	Base.m_JumpHeld = false;
	Base.m_HookState = Core.m_HookState == HOOK_FLYING ? 1 : (Core.HookedPlayer() >= 0 || Core.m_HookState == HOOK_GRABBED ? 2 : 0);
	Base.m_HookPos = Base.m_HookState ? Core.m_HookPos : Core.m_Pos;
	Base.m_HookDir = Core.m_HookDir;
	Base.m_EnemyPos = TargetPos;
	Base.m_EnemyVel = pTarget->m_Vel;
	Base.m_HammerCd = 0;
	Base.m_HammerHits = 0;
	Base.m_HookHits = 0;
	Base.m_Tick = 0;

	vec2 NavPos = TargetPos;
	bool bNav = false;
	if(!bGoal && distance(TargetPos, Core.m_Pos) > 150.0f && !AiBotLineClear(pCol, Core.m_Pos, TargetPos))
		bNav = AiBotNextWaypoint(pCol, Core.m_Pos, TargetPos, &NavPos);

	CAiBotPlanNode Best;
	const int Horizon = 20;
	const int BeamWidth = 22;
	if(!AiBotSearch(pCol, Base, Goal, bGoal, NavPos, bNav, Horizon, BeamWidth, Best))
		return false;

	int Dir = Best.m_FirstDir;
	int Jump = Best.m_FirstJump;
	int Hook = Best.m_FirstHook;
	int Fire = 0;
	int Wanted = WEAPON_HAMMER + 1;
	const float TargetDist = distance(TargetPos, Core.m_Pos);
	const float LeadTicks = TargetDist / 70.0f;
	const float Lead = LeadTicks < 1.0f ? 1.0f : (LeadTicks > 9.0f ? 9.0f : LeadTicks);
	const vec2 Predicted = TargetPos + pTarget->m_Vel * (Lead * 0.5f);
	vec2 Aim = normalize(Predicted - Core.m_Pos + vec2(0.001f, 0.0f));
	if(Hook != 0 && Best.m_FirstAim.x != 0.0f && Best.m_FirstAim.y != 0.0f)
		Aim = Best.m_FirstAim;

	const bool bHolding = Core.HookedPlayer() >= 0;
	const bool bWallHooked = Core.m_HookState == HOOK_GRABBED && Core.HookedPlayer() < 0;
	if(bHolding)
		Hook = 1;
	else if(bWallHooked || Core.m_HookState == HOOK_FLYING)
		Hook = 0;

	const float Dist = distance(TargetPos, Core.m_Pos);
	// Same hit test as the hammer itself: target center within 42 units of
	// the hammer point 21 units in front of the tee.
	// Predict the enemy path with the real world physics when available.
	vec2 aPred[11];
	int NumPred = 0;
	if(pWorld != nullptr)
		NumPred = AiBotPredictEnemy(pWorld, LocalId, TargetPos, aPred, 10);
	const vec2 NextTarget = NumPred >= 1 ? aPred[1] : TargetPos + pTarget->m_Vel;
	if(Hook != 0 && NumPred >= 1)
	{
		const int HT = Dist < 80.0f ? 1 : (int)(Dist / 80.0f + 0.5f);
		const int Idx = HT < 1 ? 1 : (HT > NumPred ? NumPred : HT);
		Aim = normalize(aPred[Idx] - Core.m_Pos + vec2(0.001f, 0.0f));
	}
	else if(NumPred >= 1)
		Aim = normalize(NextTarget - Core.m_Pos + vec2(0.001f, 0.0f));

	const vec2 HammerAt = Core.m_Pos + Aim * 21.0f;
	if(distance(HammerAt, TargetPos) < 42.0f || distance(HammerAt, NextTarget) < 42.0f)
		Fire = 1;
	// Step back if the enemy is closer than hammer spacing.
	if(Dist < 36.0f && Dir == 0)
	{
		const float DX = TargetPos.x - Core.m_Pos.x;
		Dir = DX > 0.0f ? -1 : 1;
	}

	// Optional gun finish (flag 9, off by default): shoot a frozen target.
	const bool bGun = IosAiGetFlag(9) != 0;
	if(bGun && !bHolding && pTarget->m_Frozen && Dist > 70.0f && Dist < 320.0f && AiBotLineClear(pCol, Core.m_Pos, TargetPos))
	{
		for(int g : {WEAPON_LASER, WEAPON_GRENADE, WEAPON_SHOTGUN})
		{
			if(Core.m_aWeapons[g].m_Got)
			{
				Wanted = g + 1;
				break;
			}
		}
		if(Wanted != WEAPON_HAMMER + 1 && Core.m_ActiveWeapon == Wanted - 1)
		{
			Aim = normalize(TargetPos - Core.m_Pos + vec2(0.001f, 0.0f));
			if((s_Tick % 10) < 3)
				Fire = 1;
			else
				Fire = 0;
		}
	}
	else if(Core.m_ActiveWeapon != WEAPON_HAMMER)
	{
		Fire = 0;
	}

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
