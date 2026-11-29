// hello.cpp -- first cluster test: every rank prints its number and its machine.
// Run with: mpirun --hostfile ~/hosts -np 8 <tailscale MCA flags> ./hello
// If all three VM names appear, SSH, Tailscale and Open MPI are set up correctly.
#include <mpi.h>
#include <cstdio>

int main(int argc, char** argv) {
    MPI_Init(&argc, &argv);
    int rank, size, len;
    char name[MPI_MAX_PROCESSOR_NAME];
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);
    MPI_Get_processor_name(name, &len);     // the host name of the VM this rank runs on
    std::printf("Hello from rank %d of %d on %s\n", rank, size, name);
    MPI_Finalize();
    return 0;
}
