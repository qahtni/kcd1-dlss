/* Standalone test process with a live D3D fixture. The result has been written
 * synchronously. Avoid running DLL detach callbacks on the test fixture
 * during Wine shutdown, which can abort after all assertions completed. */
static void finish_test(int failures)
{
    TerminateProcess(GetCurrentProcess(), failures ? 1 : 0);
    ExitProcess(1);  /* TerminateProcess failed */
}
