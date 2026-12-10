#if defined(_WIN32)
#define COMM_TEST_EXPORT __declspec(dllexport)
#else
#define COMM_TEST_EXPORT __attribute__((visibility("default")))
#endif

extern "C" COMM_TEST_EXPORT int comm_plugin_add(int a, int b)
{
    return a + b;
}

extern "C" COMM_TEST_EXPORT const char* comm_plugin_name()
{
    return "comm_test_plugin";
}

#if defined(__linux__) && defined(__ELF__)
// dlsym must distinguish an absolute zero symbol from a missing symbol.
__asm__(".globl comm_plugin_null\n.set comm_plugin_null, 0");
#endif
