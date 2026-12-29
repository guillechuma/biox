/* Link with src/cli.c compiled with -Dmain=bx_cli_main. */
#undef main
#include <fenv.h>

int bx_cli_main(int argc, char **argv);

int main(int argc, char **argv)
{
    if (fesetround(FE_DOWNWARD) != 0)
        return 99;
    return bx_cli_main(argc, argv);
}
