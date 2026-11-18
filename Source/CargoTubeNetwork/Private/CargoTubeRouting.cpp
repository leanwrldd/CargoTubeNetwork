#include "CargoTubeRouting.h"

#include "CargoTubeBuildable.h"

namespace
{
	/** Dijkstra node: we are standing at one end of a tube, having arrived there by `PrevNode`. */
	struct FNode
	{
		ACargoTubeBuildable* Tube = nullptr;
		int32 End = 0;          // the end of Tube we are at (entered through)
		float Cost = 0.f;
		int32 Prev = -1;        // index into the node list; -1 = came from the start tube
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
	auto Relax = [&](ACargoTubeBuildable* tube, int32 end, float cost, int32 prev)
	{
		if (!tube) return;
		const TPair<ACargoTubeBuildable*, int32> key(tube, end);
		if (int32* existing = index.Find(key))
		{
			if (!nodes[*existing].Done && cost < nodes[*existing].Cost) { nodes[*existing].Cost = cost; nodes[*existing].Prev = prev; }
			return;
		}
		index.Add(key, nodes.Num());
		nodes.Add({tube, end, cost, prev, false});
	};

	// Leave the start tube through either end.
	for (int32 end = 0; end < 2; ++end)
	{
		int32 theirEnd;
		ACargoTubeBuildable* next = startTube->GetNeighbour(end, theirEnd);
		Relax(next, theirEnd, FMath::Abs(EndDistance(startTube, end) - startDistance), -1);
	}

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
		int32 theirEnd;
		ACargoTubeBuildable* next = node.Tube->GetNeighbour(1 - node.End, theirEnd);
		Relax(next, theirEnd, node.Cost + node.Tube->GetTubeLength(), cur);
	}

	if (best == TNumericLimits<float>::Max()) return -1.f;

	if (out_legs)
	{
		out_legs->Reset();
		if (bestNode < 0)
		{
			out_legs->Add({startTube, startDistance, goalDistance});
			return best;
		}
		// Walk back from the goal node, collecting full-tube legs, then the partial first and last legs.
		TArray<FCargoTubeLeg> reversed;
		const FNode& goal = nodes[bestNode];
		reversed.Add({goal.Tube, EndDistance(goal.Tube, goal.End), goalDistance});
		for (int32 i = goal.Prev; i >= 0; i = nodes[i].Prev)
			reversed.Add({nodes[i].Tube, EndDistance(nodes[i].Tube, nodes[i].End), EndDistance(nodes[i].Tube, 1 - nodes[i].End)});
		// The first node was entered from the start tube; work out which start end that was.
		int32 firstIndex = bestNode;
		while (nodes[firstIndex].Prev >= 0) firstIndex = nodes[firstIndex].Prev;
		const FNode& first = nodes[firstIndex];
		int32 startEnd = 0;
		for (int32 end = 0; end < 2; ++end)
		{
			int32 theirEnd;
			if (startTube->GetNeighbour(end, theirEnd) == first.Tube && theirEnd == first.End) { startEnd = end; break; }
		}
		out_legs->Add({startTube, startDistance, EndDistance(startTube, startEnd)});
		for (int32 i = reversed.Num() - 1; i >= 0; --i) out_legs->Add(reversed[i]);
	}
	return best;
}
