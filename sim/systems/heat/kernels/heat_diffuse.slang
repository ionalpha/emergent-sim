// Heat diffusion over one chunk of cells.
//
// State is integer fixed-point (16.16 degrees Celsius), so every GPU and CPU computes the same
// result. Each step reads `current` and writes `next`; no cell reads a value written in the
// same step, so the order cells run in never changes the result.
//
// Conservation: the flow from cell a to cell b is trunc((a - b) * k / d). Integer division
// truncates toward zero, so flow(b, a) is exactly -flow(a, b) and the sum over the chunk is
// unchanged by diffusion. Cells outside the chunk are treated as walls (no flow). The one
// source cell (the radiator) adds exactly `sourceAmount` per step, so after n steps the total
// is the starting total plus n * sourceAmount.
//
// This file is compiled twice: to SPIR-V for Godot's RenderingDevice and to C++ for the CPU
// build. Both must produce identical bytes; sim/systems/heat/tests/heat_tests.cpp
// checks the CPU side against an independent reference, and hosts/godot/tests/gpu_parity.tscn checks the
// GPU against the CPU.

struct HeatParams
{
    int3 size;          // cells per axis
    int conductivity;   // k
    int divisor;        // d; stability needs 6 * k < d
    int sourceIndex;    // cell that receives heat each step, or -1 for none
    int sourceAmount;   // heat added to that cell per step (16.16)
    int pad0;
};

[[vk::binding(0, 0)]] StructuredBuffer<HeatParams> params;
[[vk::binding(1, 0)]] StructuredBuffer<int> current;
[[vk::binding(2, 0)]] RWStructuredBuffer<int> next;

int cellIndex(int3 p, int3 size)
{
    return (p.z * size.y + p.y) * size.x + p.x;
}

int flowFrom(int3 p, int3 offset, int self, HeatParams prm)
{
    int3 q = p + offset;
    if (any(q < int3(0, 0, 0)) || any(q >= prm.size))
        return 0;
    int other = current[cellIndex(q, prm.size)];
    return ((other - self) * prm.conductivity) / prm.divisor;
}

[shader("compute")]
[numthreads(4, 4, 4)]
void heatDiffuse(uint3 id : SV_DispatchThreadID)
{
    HeatParams prm = params[0];
    int3 p = int3(id);
    if (any(p >= prm.size))
        return;

    int i = cellIndex(p, prm.size);
    int self = current[i];
    int delta = flowFrom(p, int3( 1, 0, 0), self, prm)
              + flowFrom(p, int3(-1, 0, 0), self, prm)
              + flowFrom(p, int3( 0, 1, 0), self, prm)
              + flowFrom(p, int3( 0,-1, 0), self, prm)
              + flowFrom(p, int3( 0, 0, 1), self, prm)
              + flowFrom(p, int3( 0, 0,-1), self, prm);
    int source = (i == prm.sourceIndex) ? prm.sourceAmount : 0;
    next[i] = self + delta + source;
}
