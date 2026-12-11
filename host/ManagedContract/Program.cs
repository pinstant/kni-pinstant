// SPDX-License-Identifier: MIT
using System.Runtime.InteropServices;
internal static class Program
{
    private static int Main()
    {
        int passed = RuntimeContract.Run();
        Console.WriteLine($"HOST ONLY: framework={RuntimeInformation.FrameworkDescription}; architecture={RuntimeInformation.ProcessArchitecture}; checks={passed}/15");
        Console.WriteLine("Contract: collectible cyclic graph, live roots, typed catch/filter, finally, generics and zeroed arrays.");
        int threaded = ThreadedContract.Run();
        Console.WriteLine($"HOST ONLY: three managed threads, TLS isolation, worker roots across GC, barriers/join/atomics: {threaded}/15");
        return passed == 15 && threaded == 15 ? 0 : 1;
    }
}
