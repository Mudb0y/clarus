/* The production reader must reject a well-formed legacy decision
   even when it would return a constant for every input. */
#include "t_clm_blob.h"
#include "test.h"

int main(void)
{
    tb b = { 0 };
    size_t size;
    clarus_clm m;
    tb_node(&b, CLM_N_LEAF, 0, 100, 0);
    tb_out(&b, "duration", CLM_O_TREE_INT, 0, CLM_U_MS, 0, 1, 1);
    uint8_t *blob = tb_finish(&b, &size);
    CHECK_EQ(clarus_clm_open(&m, blob, size, NULL, NULL), CLARUS_E_DATA);
    free(blob);
    return clarus_test_end();
}
