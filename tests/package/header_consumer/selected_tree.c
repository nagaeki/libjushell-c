#define JUSHELL_RESULT_IMPLEMENTATION
#define JUSHELL_SCHEMA_IMPLEMENTATION
#define JUSHELL_TREE_IMPLEMENTATION
#include <jushell/tree.h>

int
main(void)
{
    jushell_result *result = NULL;
    jushell_path *path = jushell_path_create("/tree", 5, &result);
    int status = path == NULL ? 1 : 0;

    jushell_path_destroy(path);
    jushell_result_destroy(result);
    return status;
}
