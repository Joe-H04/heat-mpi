// main.cpp -- command-line interface, stability check, output and summary line
//
// Flow of a run:
//   1. MPI_Init; parse the options; refuse an unstable r (r > 1/4) unless --force
//   2. compute dt and the number of steps from N, r and T (or --steps)
//   3. sanity checks (serial needs 1 process, at least one row/column per process)
//   4. run_serial / run_strips / run_blocks  (the time loop, timed)
//   5. rank 0 writes the field file, prints ONE summary line (key=value), and for
//      test V the error against the exact solution
// The summary line is what scripts/perf_runs.py and check_decomp.sh read.
#include "common.hpp"

#include <mpi.h>

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

void usage()
{
    std::fprintf(stderr,
        "usage: heat --case {1|2|V} --N <intervals> --r <alpha*dt/h^2>\n"
        "            (--T <final time> | --steps <count>)\n"
        "            [--out <file>] [--decomp serial|strips|blocks] [--force]\n"
        "            [--snap <file> --frames <F>]\n"
        "\n"
        "  --case    1: four hot edges, 2: hot top and bottom, V: verification test\n"
        "  --N       number of intervals per direction (grid of (N+1)x(N+1) nodes)\n"
        "  --r       alpha*dt/h^2; must be <= 0.25 (stability limit)\n"
        "  --T       final time; dt is chosen so T/dt is an integer and r is not exceeded\n"
        "  --steps   fixed number of time steps (dt = r*h^2)\n"
        "  --out     write the final field: raw little-endian doubles, row-major\n"
        "  --decomp  serial (default), strips or blocks\n"
        "  --force   run even if r is unstable (only for the Task 6.7 experiment)\n"
        "  --snap    live demo: write F+1 snapshots of the field to <file> (not timed),\n"
        "            plus a description in <file>.json\n"
        "  --frames  number of snapshot intervals F (with --snap)\n");
}

// Strict number parsing: the whole string must be a number ("12abc" is refused)
bool to_long(const char* s, long& v)
{
    errno = 0;
    char* end = nullptr;
    v = std::strtol(s, &end, 10);
    return errno == 0 && end != s && *end == '\0';
}

bool to_double(const char* s, double& v)
{
    errno = 0;
    char* end = nullptr;
    v = std::strtod(s, &end);
    return errno == 0 && end != s && *end == '\0' && std::isfinite(v);
}

// Parses argv into p. Returns false and sets err on any problem.
bool parse(int argc, char** argv, Params& p, std::string& err)
{
    for (int k = 1; k < argc; ++k) {
        const std::string a = argv[k];
        if (a == "--help" || a == "-h") { err = "help"; return false; }
        if (a == "--force") { p.force = true; continue; }

        if (k + 1 >= argc) { err = "missing value after " + a; return false; }
        const char* v = argv[++k];

        if (a == "--case") {
            const std::string s = v;
            if (s == "1" || s == "2") p.test_case = s[0];
            else if (s == "V" || s == "v") p.test_case = 'V';
            else { err = "--case must be 1, 2 or V"; return false; }
        } else if (a == "--N") {
            long n;
            if (!to_long(v, n) || n < 2 || n > 1000000) { err = "--N must be an integer >= 2"; return false; }
            p.N = static_cast<int>(n);
        } else if (a == "--r") {
            if (!to_double(v, p.r) || p.r <= 0.0) { err = "--r must be a positive number"; return false; }
        } else if (a == "--T") {
            if (!to_double(v, p.T) || p.T <= 0.0) { err = "--T must be a positive number"; return false; }
        } else if (a == "--steps") {
            if (!to_long(v, p.steps) || p.steps < 0) { err = "--steps must be an integer >= 0"; return false; }
        } else if (a == "--out") {
            p.out = v;
        } else if (a == "--snap") {
            p.snap = v;
        } else if (a == "--frames") {
            long f;
            if (!to_long(v, f) || f < 1 || f > 10000) { err = "--frames must be an integer from 1 to 10000"; return false; }
            p.frames = static_cast<int>(f);
        } else if (a == "--decomp") {
            p.decomp = v;
            if (p.decomp != "serial" && p.decomp != "strips" && p.decomp != "blocks") {
                err = "--decomp must be serial, strips or blocks"; return false;
            }
        } else {
            err = "unknown option " + a; return false;
        }
    }

    if ((p.T > 0.0) == (p.steps >= 0)) { err = "give exactly one of --T and --steps"; return false; }
    if (p.snap.empty() != (p.frames == 0)) { err = "--snap and --frames go together"; return false; }

    // Stability check (Task 6.3): the explicit 2D scheme is stable only for r <= 1/4.
    // Above it the checkerboard mode grows by |1 - 8r| > 1 per step and the
    // solution explodes; --force exists only to show that (results/unstable.png).
    if (p.r > R_MAX && !p.force) {
        char buf[256];
        std::snprintf(buf, sizeof buf,
            "r = %g is unstable: the explicit 2D scheme requires r = alpha*dt/h^2 <= %g "
            "(von Neumann analysis, Task 6.3). Use a smaller --r.", p.r, R_MAX);
        err = buf;
        return false;
    }

    // Time step (alpha = 1). r = dt/h^2, so dt = r h^2: halving h means 4x smaller
    // dt and 4x more steps -- the price of an explicit scheme.
    p.h = 1.0 / p.N;
    const double h2 = p.h * p.h;
    if (p.steps >= 0) {
        p.dt = p.r * h2;
    } else {
        // smallest number of steps with dt <= r*h^2; the small tolerance stops
        // rounding (e.g. 64.000000001) from adding a step
        p.steps = static_cast<long>(std::ceil(p.T / (p.r * h2) - 1e-9));
        if (p.steps < 1) p.steps = 1;
        p.dt = p.T / static_cast<double>(p.steps);
    }
    p.r_eff = p.dt / h2;
    return true;
}

// Each rank sends its machine name to rank 0 (MPI_Gather), which counts them.
// Which machines the ranks ran on, in rank order of first appearance, e.g.
// "heat-mac:4,heat-win1:2,heat-win2:2". Collective: every rank must call it.
// Returns the text on rank 0 and the number of machines in `nodes`.
// Also fills rank_hosts (rank 0 only): the machine of every rank, in rank order.
std::string hosts_summary(int rank, int size, int& nodes, std::vector<std::string>& rank_hosts)
{
    char name[MPI_MAX_PROCESSOR_NAME] = {0};
    int len = 0;
    MPI_Get_processor_name(name, &len);
    std::vector<char> all(rank == 0 ? static_cast<std::size_t>(size) * MPI_MAX_PROCESSOR_NAME : 1);
    MPI_Gather(name, MPI_MAX_PROCESSOR_NAME, MPI_CHAR, all.data(), MPI_MAX_PROCESSOR_NAME, MPI_CHAR,
               0, MPI_COMM_WORLD);
    nodes = 0;
    if (rank != 0) return "";
    std::vector<std::string> names;
    std::vector<int> counts;
    for (int q = 0; q < size; ++q) {
        const std::string h(&all[static_cast<std::size_t>(q) * MPI_MAX_PROCESSOR_NAME]);
        rank_hosts.push_back(h);
        std::size_t k = 0;
        while (k < names.size() && names[k] != h) ++k;
        if (k == names.size()) { names.push_back(h); counts.push_back(0); }
        ++counts[k];
    }
    std::string s;
    for (std::size_t k = 0; k < names.size(); ++k)
        s += (k ? "," : "") + names[k] + ":" + std::to_string(counts[k]);
    nodes = static_cast<int>(names.size());
    return s;
}

// The field files are raw little-endian doubles (read by Python and the web
// viewer). x86-64 and ARM64 are both little-endian; this guards against others.
bool little_endian()
{
    const std::uint16_t x = 1;
    unsigned char b;
    std::memcpy(&b, &x, 1);
    return b == 1;
}

bool write_field(const std::string& file, const std::vector<double>& u)
{
    std::FILE* f = std::fopen(file.c_str(), "wb");
    if (!f) return false;
    const std::size_t written = std::fwrite(u.data(), sizeof(double), u.size(), f);
    return std::fclose(f) == 0 && written == u.size();
}

} // namespace

int main(int argc, char** argv)
{
    MPI_Init(&argc, &argv);                 // start MPI: from here every process runs this code
    int rank = 0, size = 1;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    Params p;
    std::string err;
    // every rank parses the same command line, so every rank gets the same Params
    if (!parse(argc, argv, p, err)) {
        if (rank == 0) {
            if (err != "help") std::fprintf(stderr, "heat: error: %s\n\n", err.c_str());
            usage();
        }
        MPI_Finalize();
        return err == "help" ? 0 : 1;
    }

    if (p.decomp == "serial" && size != 1) {
        if (rank == 0) std::fprintf(stderr, "heat: error: --decomp serial must run with 1 process (got %d)\n", size);
        MPI_Finalize();
        return 1;
    }
    int Py = 1, Px = 1;                     // process grid (rows x columns)
    if (p.decomp == "strips") Py = size;
    if (p.decomp == "blocks") block_dims(size, Py, Px);
    if (p.decomp == "blocks" && (Py > p.N - 1 || Px > p.N - 1)) {
        if (rank == 0)
            std::fprintf(stderr, "heat: error: --decomp blocks needs at least one interior row and column "
                                 "per process (grid %d x %d, N-1 = %d)\n", Py, Px, p.N - 1);
        MPI_Finalize();
        return 1;
    }
    if (p.decomp == "strips" && size > p.N - 1) {
        if (rank == 0)
            std::fprintf(stderr, "heat: error: --decomp strips needs at least one interior row per process "
                                 "(P = %d > N-1 = %d)\n", size, p.N - 1);
        MPI_Finalize();
        return 1;
    }
    if (!little_endian()) {
        std::fprintf(stderr, "heat: error: this machine is not little-endian\n");
        MPI_Finalize();
        return 1;
    }
    if (p.r_eff > R_MAX && rank == 0)
        std::fprintf(stderr, "heat: warning: running with unstable r = %g because of --force\n", p.r_eff);

    // ---- time stepping ----
    // The full field is only assembled when it is needed (output file or test V),
    // so timing runs on large grids do not gather (N+1)^2 values on rank 0.
    const bool need_field = !p.out.empty() || p.test_case == 'V';
    std::vector<double> u;
    Snapshots snap;                         // live demo only; frames = 0 means none
    snap.frames = p.frames;
    snap.steps = p.steps;
    int snap_ok = 1;
    if (p.frames > 0 && rank == 0) {
        snap.file = std::fopen(p.snap.c_str(), "wb");
        if (!snap.file) snap_ok = 0;
    }
    // only rank 0 opens the file; it tells everyone whether that worked, so that
    // all ranks stop together instead of some waiting forever in a collective call
    MPI_Bcast(&snap_ok, 1, MPI_INT, 0, MPI_COMM_WORLD);
    if (!snap_ok) {
        if (rank == 0) std::fprintf(stderr, "heat: error: could not open %s\n", p.snap.c_str());
        MPI_Finalize();
        return 1;
    }
    // ---- the time loop: one of the three versions ----
    Timing tm;
    if (p.decomp == "serial")      tm = run_serial(p, u, snap);
    else if (p.decomp == "strips") tm = run_strips(p, u, need_field, snap);
    else                           tm = run_blocks(p, u, need_field, snap);
    if (snap.file) std::fclose(snap.file);
    const double t_final = static_cast<double>(p.steps) * p.dt;

    // after the timed loop, so it does not affect the times
    int nodes = 0;
    std::vector<std::string> rank_hosts;    // machine of every rank (rank 0 only)
    const std::string hosts = hosts_summary(rank, size, nodes, rank_hosts);

    // every rank's own times, collected on rank 0 for the demo viewer (after the
    // timed loop, so it does not affect the times; 3 doubles per rank)
    const double my_times[3] = {tm.my_total, tm.my_comp, tm.my_comm};
    std::vector<double> rank_times(rank == 0 ? static_cast<std::size_t>(3) * size : 3);
    MPI_Gather(my_times, 3, MPI_DOUBLE, rank_times.data(), 3, MPI_DOUBLE, 0, MPI_COMM_WORLD);

    // Only rank 0 holds the field and the times
    if (rank != 0) {
        MPI_Finalize();
        return 0;
    }

    // ---- output ----
    int status = 0;
    if (!p.out.empty() && !write_field(p.out, u)) {
        std::fprintf(stderr, "heat: error: could not write %s\n", p.out.c_str());
        status = 1;
    }

    // ---- summary line (key=value) ----
    std::printf("decomp=%s P=%d Py=%d Px=%d case=%c N=%d steps=%ld r=%.6g dt=%.6e T=%.6g "
                "t_total=%.6f t_comp=%.6f t_comm=%.6f nodes=%d hosts=%s",
                p.decomp.c_str(), size, Py, Px, p.test_case, p.N, p.steps, p.r_eff, p.dt, t_final,
                tm.total, tm.comp, tm.comm, nodes, hosts.c_str());

    if (p.test_case == 'V') {
        // error against the exact solution, over all nodes (boundary error is 0):
        //   max norm  e_inf = max |e|
        //   L2 norm   e_l2  = sqrt(h^2 * sum e^2)  (discrete version of the integral)
        // scripts/convergence.py runs N = 16..256 and computes the order
        // p = log2(e_N / e_2N) from these numbers: we get p = 2.000.
        const int nx = p.N + 1;
        double e_inf = 0.0, e_sq = 0.0;
        for (int j = 0; j <= p.N; ++j)
            for (int i = 0; i <= p.N; ++i) {
                const double e = u[idx(i, j, nx)] - exact_V(i * p.h, j * p.h, t_final);
                e_inf = std::fmax(e_inf, std::fabs(e));
                e_sq += e * e;
            }
        const double e_l2 = std::sqrt(p.h * p.h * e_sq);   // ||e||_{2,h}
        std::printf(" err_inf=%.6e err_l2=%.6e", e_inf, e_l2);
    }
    std::printf("\n");

    // live demo: describe the snapshot file for the web viewer
    if (p.frames > 0) {
        const std::string meta = p.snap + ".json";
        std::FILE* f = std::fopen(meta.c_str(), "w");
        if (f) {
            std::fprintf(f, "{\"case\": \"%c\", \"N\": %d, \"frames\": %d, \"steps\": %ld, "
                            "\"r\": %.6g, \"dt\": %.6e, \"T\": %.6g, \"decomp\": \"%s\", \"P\": %d, "
                            "\"Py\": %d, \"Px\": %d, \"hosts\": \"%s\", \"t_total\": %.6f, "
                            "\"t_comp\": %.6f, \"t_comm\": %.6f",
                         p.test_case, p.N, p.frames, p.steps, p.r_eff, p.dt, t_final, p.decomp.c_str(),
                         size, Py, Px, hosts.c_str(), tm.total, tm.comp, tm.comm);
            // which machine each rank ran on, and each rank's own times [total, comp, comm]
            std::fprintf(f, ", \"rank_hosts\": [");
            for (int q = 0; q < size; ++q)
                std::fprintf(f, "%s\"%s\"", q ? ", " : "", rank_hosts[static_cast<std::size_t>(q)].c_str());
            std::fprintf(f, "], \"rank_times\": [");
            for (int q = 0; q < size; ++q) {
                const double* t3 = &rank_times[static_cast<std::size_t>(3) * q];
                std::fprintf(f, "%s[%.6f, %.6f, %.6f]", q ? ", " : "", t3[0], t3[1], t3[2]);
            }
            std::fprintf(f, "]}\n");
            std::fclose(f);
        } else {
            std::fprintf(stderr, "heat: error: could not write %s\n", meta.c_str());
            status = 1;
        }
    }

    MPI_Finalize();
    return status;
}
