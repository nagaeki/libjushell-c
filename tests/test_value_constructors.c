#include <jushell/jushell.h>

#include <math.h>
#include <stdio.h>

static int failures;

#define CHECK(condition)                                                   \
    do {                                                                   \
        if (!(condition)) {                                                \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__,        \
                    __LINE__, #condition);                                 \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static void
test_successful_constructors_leave_no_error(void)
{
    jushell_value *value;
    jushell_result *result = NULL;

    value = jushell_value_string("value", 5, &result);
    CHECK(value != NULL);
    CHECK(result == NULL);
    jushell_value_destroy(value);

    value = jushell_value_int64(-1, &result);
    CHECK(value != NULL);
    CHECK(result == NULL);
    jushell_value_destroy(value);

    value = jushell_value_uint64(1, &result);
    CHECK(value != NULL);
    CHECK(result == NULL);
    jushell_value_destroy(value);

    value = jushell_value_double(1.5, &result);
    CHECK(value != NULL);
    CHECK(result == NULL);
    jushell_value_destroy(value);

    value = jushell_value_bool(true, &result);
    CHECK(value != NULL);
    CHECK(result == NULL);
    jushell_value_destroy(value);

    value = jushell_value_enum("inet", 4, &result);
    CHECK(value != NULL);
    CHECK(result == NULL);
    jushell_value_destroy(value);
}

static void
test_invalid_input_reports_structured_error(void)
{
    jushell_value *value;
    jushell_result *result = NULL;

    value = jushell_value_string(NULL, 1, &result);
    CHECK(value == NULL);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(jushell_result_message(result) != NULL);
    jushell_result_destroy(result);

    result = NULL;
    value = jushell_value_double(NAN, &result);
    CHECK(value == NULL);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(jushell_result_message(result) != NULL);
    jushell_result_destroy(result);

    result = NULL;
    value = jushell_value_enum(NULL, 0, &result);
    CHECK(value == NULL);
    CHECK(result != NULL);
    CHECK(jushell_result_status(result) == JUSHELL_STATUS_INVALID_VALUE);
    CHECK(jushell_result_message(result) != NULL);
    jushell_result_destroy(result);
}

int
main(void)
{
    test_successful_constructors_leave_no_error();
    test_invalid_input_reports_structured_error();
    if (failures != 0) {
        fprintf(stderr, "%d test check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
