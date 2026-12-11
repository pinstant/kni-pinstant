// SPDX-License-Identifier: MIT
// Three managed threads: main plus two workers, matching the planned game cores.
using System;
using System.Threading;
using System.Runtime.InteropServices;

internal static class ThreadedContract
{
    [ThreadStatic] private static int identity;
    private sealed class Node { public int Value; public Node Next = null!; }
    [UnmanagedCallersOnly(EntryPoint = "managed_thread_contract")]
    public static int NativeEntry() { return Run(); }
    public static int Run()
    {
        const int phases = 8;
        int errors = 0, completed = 0;
        identity = 33;
        using (var barrier = new Barrier(3))
        {
            Thread MakeWorker(int id)
            {
                return new Thread(() => {
                    identity = id;
                    var roots = new Node[64];
                    for (int phase = 0; phase < phases; ++phase)
                    {
                        for (int i = 0; i < 512; ++i)
                        {
                            var node = new Node { Value = phase * 1000 + i };
                            node.Next = new Node { Value = id, Next = node };
                            roots[i % roots.Length] = node;
                        }
                        barrier.SignalAndWait(); // Main collects while workers keep live graphs.
                        barrier.SignalAndWait();
                        if (identity != id || roots[63].Value != phase * 1000 + 511 || roots[63].Next.Value != id)
                            Interlocked.Increment(ref errors);
                        Interlocked.Increment(ref completed);
                    }
                    GC.KeepAlive(roots);
                });
            }
            var a = MakeWorker(11); var b = MakeWorker(22);
            a.Start(); b.Start();
            for (int phase = 0; phase < phases; ++phase)
            {
                GC.Collect(); // Workers may be allocating here.
                barrier.SignalAndWait();
                GC.Collect();
                barrier.SignalAndWait();
            }
            a.Join(); b.Join();
        }
        return errors == 0 && completed == phases * 2 && identity == 33 ? 15 : 0;
    }
}
