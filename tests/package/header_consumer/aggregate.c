#define JUSHELL_IMPLEMENTATION
#include <jushell/jushell.h>

int
main(void)
{
    return JUSHELL_ABI_VERSION == 1u ? 0 : 1;
}
