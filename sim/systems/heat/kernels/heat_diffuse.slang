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

// Flow into a cell from a neighbour. Truncating division makes flow(b, a) exactly
// -flow(a, b), which is what keeps the chunk total unchanged.
int flowFrom(int other, int self, HeatParams prm)
{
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

    // Neighbours are tested one axis at a time with plain comparisons: a cell outside the chunk
    // is a wall and contributes nothing. This is the same arithmetic as testing the offset
    // vector against the size, without building a vector per neighbour.
    int i = cellIndex(p, prm.size);
    int self = current[i];
    int strideY = prm.size.x;
    int strideZ = prm.size.x * prm.size.y;
    int delta = 0;
    if (p.x + 1 < prm.size.x) delta += flowFrom(current[i + 1], self, prm);
    if (p.x > 0)              delta += flowFrom(current[i - 1], self, prm);
    if (p.y + 1 < prm.size.y) delta += flowFrom(current[i + strideY], self, prm);
    if (p.y > 0)              delta += flowFrom(current[i - strideY], self, prm);
    if (p.z + 1 < prm.size.z) delta += flowFrom(current[i + strideZ], self, prm);
    if (p.z > 0)              delta += flowFrom(current[i - strideZ], self, prm);
    int source = (i == prm.sourceIndex) ? prm.sourceAmount : 0;
    next[i] = self + delta + source;
}
