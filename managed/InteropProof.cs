// SPDX-License-Identifier: MIT
// Deliberately small bootstrap. ZeroLib allocates but DOES NOT COLLECT.
using System.Runtime.InteropServices;

internal class Counter
{
    protected readonly int Seed;
    public Counter(int seed) { Seed = seed; }
    public virtual int Next(int index) { return Seed + index; }
}
internal sealed class TripleCounter : Counter
{
    public TripleCounter(int seed) : base(seed) { }
    public override int Next(int index) { return Seed + index * 3 + 7; }
}
internal static class InteropProof
{
    [DllImport("pinstant_probe", EntryPoint = "probe_record")]
    private static extern void Record(int stage, int result);
    [DllImport("pinstant_probe", EntryPoint = "probe_add")]
    private static extern int Add(int left, int right);

    [UnmanagedCallersOnly(EntryPoint = "managed_probe_run")]
    public static int Run(int seed)
    {
        Record(1, seed);
        Counter counter = new TripleCounter(seed);
        int[] values = new int[8];
        int zero = 0;
        for (int i = 0; i < values.Length; i++) zero |= values[i];
        Record(2, zero);
        int sum = 0;
        for (int i = 0; i < values.Length; i++)
        {
            values[i] = counter.Next(i);
            sum += values[i];
        }
        Record(3, sum);
        int answer = Add(sum, 17);
        Record(4, answer);
        return answer;
    }
}
