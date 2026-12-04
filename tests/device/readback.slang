// checks/graph.cpp, verifyGraphReadback: writes the number of the frame being recorded into a per-frame buffer,
// which the CPU reads back when the frame slot comes round again.

struct ReadbackConstants
{
    uint* output; // The recorded frame's copy of "FrameNumber"
    uint frame;
}

[[vk::push_constant]] ConstantBuffer<ReadbackConstants> push;

[shader("compute")]
[numthreads(1, 1, 1)]
func readbackMain()
{
    push.output[0] = push.frame;
}
