// SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

internal static class RuntimeContract
{
    private sealed class Node
    {
        public int Value;
        public Node? Next;
    }
    [MethodImpl(MethodImplOptions.NoInlining)]
    private static WeakReference<Node> DiscardedGraph()
    {
        var first = new Node { Value = 42 };
        first.Next = new Node { Value = 99, Next = first };
        return new WeakReference<Node>(first);
    }
    [UnmanagedCallersOnly(EntryPoint = "managed_gc_contract")]
    public static int NativeEntry() => Run();
    public static int Run()
    {
        int passed = 0;
        var live = new Node { Value = 123, Next = new Node { Value = 456 } };
        var discarded = DiscardedGraph();
        for (int i = 0; i < 3; ++i)
        {
            GC.Collect();
            GC.WaitForPendingFinalizers();
        }
        if (!discarded.TryGetTarget(out _) && live.Next?.Value == 456) passed |= 1;
        try { ThrowAcrossFrame(); }
        catch (InvalidOperationException e) when (e.Message == "pinstant-runtime-contract")
        { passed |= 2; }
        if (FinallyRuns() == 21) passed |= 4;
        var words = new Dictionary<string, int> { ["Pinstant"] = 42 };
        if (words["Pinstant"] == 42 && (new int[16])[15] == 0) passed |= 8;
        GC.KeepAlive(live);
        return passed;
    }
    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void ThrowAcrossFrame() => throw new InvalidOperationException("pinstant-runtime-contract");
    private static int FinallyRuns()
    {
        int value = 0;
        try { value = 20; }
        finally { value++; }
        return value;
    }
}
