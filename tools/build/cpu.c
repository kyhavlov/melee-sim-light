// Compiled for baseline x86-64. GCC's CPU checks include OS support for
// saving the vector registers. The build machine may differ from the host.
int msl_cpu_level(void)
{
    if (__builtin_cpu_supports("x86-64-v4")) {
        return 4;
    }
    if (__builtin_cpu_supports("x86-64-v3")) {
        return 3;
    }
    return __builtin_cpu_supports("fma") ? 1 : 0;
}
