#include "CargoTubeRouting.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeJunction.h"

FCargoTubeLeg FCargoTubeLeg::OnTube(ACargoTubeBuildable* tube, float from, float to)
{
	FCargoTubeLeg leg;
	leg.Tube = tube;
	leg.From = from;
	leg.To = to;
	return leg;
}

FCargoTubeLeg FCargoTubeLeg::Crossing(ACargoTubeJunction* junction, int32 inPort, int32 outPort)
{
	FCargoTubeLeg leg;
	leg.Junction = junction;
	leg.InPort = inPort;
	leg.OutPort = outPort;
	leg.From = 0.f;
	leg.To = junction ? junction->GetCrossingLength(inPort, outPort) : 0.f;
	return leg;
}

FCargoTubeLeg FCargoTubeLeg::Reversed() const
{
	FCargoTubeLeg leg = *this;
	if (IsJunction())
	{
		// Distances along a crossing always run 0 -> length; the ports swap instead.
		leg.InPort = OutPort;
		leg.OutPort = InPort;
	}
	else
	{
		leg.From = To;
		leg.To = From;
	}
	return leg;
}

namespace
{
	/**
	 * Dijkstra node: we are standing at one end of a tube, having arrived there from node `Prev` (or from the start
	 * tube), possibly through a junction.
	 */
	struct FNode
	{
		ACargoTubeBuildable* Tube = nullptr;
		int32 End = 0;          // the end of Tube we are at (entered through)
		float Cost = 0.f;
		int32 Prev = -1;        // index into the node list; -1 = came from the start tube
		int32 PrevExitEnd = 0;  // the end of the previous tube (or the start tube) we left through
		ACargoTubeJunction* Junction = nullptr;   // crossed on the way here, if any
		int32 InPort = -1;
		int32 OutPort = -1;
		bool Done = false;
	};

	float EndDistance(const ACargoTubeBuildable* tube, int32 end) { return end == 0 ? 0.f : tube->GetTubeLength(); }
}

float CargoTubeRouting::FindPath(ACargoTubeBuildable* startTube, float startDistance, ACargoTubeBuildable* goalTube,
	float goalDistance, TArray<FCargoTubeLeg>* out_legs)
{
	if (!IsValid(startTube) || !IsValid(goalTube)) return -1.f;

	float best = startTube == goalTube ? FMath::Abs(goalDistance - startDistance) : TNumericLimits<float>::Max();
	int32 bestNode = -1;   // -1 with a finite best = direct on the start tube

	TArray<FNode> nodes;
	TMap<TPair<ACargoTubeBuildable*, int32>, int32> index;
	auto Relax = [&](const FNode& candidate)
	{
		if (!candidate.Tube) return;
		const TPair<ACargoTubeBuildable*, int32> key(candidate.Tube, candidate.End);
		if (int32* existing = index.Find(key))
		{
			if (!nodes[*existing].Done && candidate.Cost < nodes[*existing].Cost) nodes[*existing] = candidate;
			return;
		}
		index.Add(key, nodes.Num());
		nodes.Add(candidate);
	};
	// Leave `tube` through `exitEnd` (having paid `cost` so far) onto whatever is linked there: the next tube, or
	// every other port of a junction that has a tube on it.
	auto Exits = [&](ACargoTubeBuildable* tube, int32 exitEnd, float cost, int32 prev)
	{
		const FCargoTubeEndLink link = tube->GetEndLink(exitEnd);
		if (link.Tube)
		{
			FNode n;
			n.Tube = link.Tube; n.End = link.TubeEnd; n.Cost = cost; n.Prev = prev; n.PrevExitEnd = exitEnd;
			Relax(n);
		}
		else if (link.Junction)
		{
			for (int32 out = 0; out < link.Junction->GetPortCount(); ++out)
			{
				if (out == link.Port) continue;
				int32 theirEnd;
				ACargoTubeBuildable* next = link.Junction->GetTubeAtPort(out, theirEnd);
				if (!next) continue;
				FNode n;
				n.Tube = next; n.End = theirEnd; n.Prev = prev; n.PrevExitEnd = exitEnd;
				n.Cost = cost + link.Junction->GetCrossingLength(link.Port, out);
				n.Junction = link.Junction; n.InPort = link.Port; n.OutPort = out;
				Relax(n);
			}
		}
	};

	// Leave the start tube through either end.
	for (int32 end = 0; end < 2; ++end) Exits(startTube, end, FMath::Abs(EndDistance(startTube, end) - startDistance), -1);

	while (true)
	{
		int32 cur = -1;
		for (int32 i = 0; i < nodes.Num(); ++i)
			if (!nodes[i].Done && (cur < 0 || nodes[i].Cost < nodes[cur].Cost)) cur = i;
		if (cur < 0 || nodes[cur].Cost >= best) break;
		nodes[cur].Done = true;
		const FNode node = nodes[cur];

		if (node.Tube == goalTube)
		{
			const float total = node.Cost + FMath::Abs(goalDistance - EndDistance(node.Tube, node.End));
			if (total < best) { best = total; bestNode = cur; }
		}
		// Ride through to the far end and on to whatever is connected there.
		Exits(node.Tube, 1 - node.End, node.Cost + node.Tube->GetTubeLength(), cur);
	}

	if (best == TNumericLimits<float>::Max()) return -1.f;

	if (out_legs)
	{
		out_legs->Reset();
		if (bestNode < 0)
		{
			out_legs->Add(FCargoTubeLeg::OnTube(startTube, startDistance, goalDistance));
			return best;
		}
		// Walk back from the goal node: each node is a full tube leg (the goal's a partial one), preceded by the
		// junction crossing that led into it, if any; the partial first leg on the start tube goes last.
		TArray<FCargoTubeLeg> reversed;
		int32 first = bestNode;
		for (int32 i = bestNode; i >= 0; i = nodes[i].Prev)
		{
			const FNode& n = nodes[i];
			const float to = i == bestNode ? goalDistance : EndDistance(n.Tube, 1 - n.End);
			reversed.Add(FCargoTubeLeg::OnTube(n.Tube, EndDistance(n.Tube, n.End), to));
			if (n.Junction) reversed.Add(FCargoTubeLeg::Crossing(n.Junction, n.InPort, n.OutPort));
			first = i;
		}
		out_legs->Add(FCargoTubeLeg::OnTube(startTube, startDistance, EndDistance(startTube, nodes[first].PrevExitEnd)));
		for (int32 i = reversed.Num() - 1; i >= 0; --i) out_legs->Add(reversed[i]);
	}
	return best;
}

FString CargoTubeRouting::DescribeLegs(const TArray<FCargoTubeLeg>& legs)
{
	FString text;
	for (const FCargoTubeLeg& leg : legs)
	{
		if (!text.IsEmpty()) text += TEXT(", ");
		if (leg.IsJunction())
			text += FString::Printf(TEXT("junction %s port %d->%d (%.0f m)"), *GetNameSafe(leg.Junction.Get()), leg.InPort, leg.OutPort, leg.Length() / 100.f);
		else
			text += FString::Printf(TEXT("tube %s %.0f->%.0f cm"), *GetNameSafe(leg.Tube.Get()), leg.From, leg.To);
	}
	return text;
}
