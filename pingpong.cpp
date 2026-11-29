// pingpong.cpp -- latency and bandwidth between two ranks (two VMs, or one VM).
//
// Rank 0 sends m bytes to rank 1, which sends them straight back (a "round trip").
// Repeated for m = 8 B ... 16 MB (doubling). One-way time = round trip / 2.
// scripts/fit_pingpong.py fits t(m) = t_s + m * t_w to these times:
//   t_s = latency (fixed cost per message, from small m),
//   1/t_w = bandwidth (from the slope at large m).
// These two numbers feed the performance model of Part 4.
#include <mpi.h>
#include <cstdio>
#include <vector>
#include <algorithm>

int main(int argc, char** argv) {
    MPI_Init(&argc, &argv);
    int rank, size;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);
    if (size != 2) {
        if (rank == 0) std::fprintf(stderr, "pingpong needs exactly 2 processes\n");
        MPI_Abort(MPI_COMM_WORLD, 1);
    }

    char name[MPI_MAX_PROCESSOR_NAME] = {0};
    char other[MPI_MAX_PROCESSOR_NAME] = {0};
    int len;
    MPI_Get_processor_name(name, &len);
    // rank 1 tells rank 0 its host name, so the output says which link was measured
    if (rank == 0) MPI_Recv(other, MPI_MAX_PROCESSOR_NAME, MPI_CHAR, 1, 99, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
    else           MPI_Send(name, len + 1, MPI_CHAR, 0, 99, MPI_COMM_WORLD);

    const long max_bytes = 16L * 1024 * 1024;
    std::vector<char> buf(max_bytes, 1);

    if (rank == 0) {
        std::printf("# rank0=%s rank1=%s\n", name, other);
        std::printf("bytes,reps,roundtrip_us,oneway_us,bandwidth_MBps\n");
    }

    for (long m = 8; m <= max_bytes; m *= 2) {
        int reps = (int)std::clamp(max_bytes / m, 10L, 200L);  // more repetitions for small messages
        int warm = 3;                       // warm-up round trips, not timed (connection set-up, caches)
        double t0 = 0.0;
        for (int it = 0; it < warm + reps; ++it) {
            if (it == warm) { MPI_Barrier(MPI_COMM_WORLD); t0 = MPI_Wtime(); }
            if (rank == 0) {
                MPI_Send(buf.data(), (int)m, MPI_CHAR, 1, 0, MPI_COMM_WORLD);
                MPI_Recv(buf.data(), (int)m, MPI_CHAR, 1, 0, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
            } else {
                MPI_Recv(buf.data(), (int)m, MPI_CHAR, 0, 0, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
                MPI_Send(buf.data(), (int)m, MPI_CHAR, 0, 0, MPI_COMM_WORLD);
            }
        }
        double t = MPI_Wtime() - t0;
        if (rank == 0) {
            double rt = t / reps, ow = rt / 2.0;    // average round trip, one-way time
            std::printf("%ld,%d,%.3f,%.3f,%.3f\n", m, reps, rt * 1e6, ow * 1e6, m / ow / 1e6);
            std::fflush(stdout);
        }
    }
    MPI_Finalize();
    return 0;
}
