/* base/base.c -- error names. */
#include "base/base.h"

const char *clarus_err_name(int err)
{
    switch (err) {
    case CLARUS_E_OK:          return "CLARUS_E_OK";
    case CLARUS_E_NOMEM:     return "CLARUS_E_NOMEM";
    case CLARUS_E_ARG:       return "CLARUS_E_ARG";
    case CLARUS_E_STATE:     return "CLARUS_E_STATE";
    case CLARUS_E_DATA:      return "CLARUS_E_DATA";
    case CLARUS_E_LIMIT:     return "CLARUS_E_LIMIT";
    case CLARUS_E_CANCELLED: return "CLARUS_E_CANCELLED";
    case CLARUS_E_INTERNAL:  return "CLARUS_E_INTERNAL";
    case CLARUS_E_NOSYS:     return "CLARUS_E_NOSYS";
    case CLARUS_E_IO:        return "CLARUS_E_IO";
    default:              return err > 0 ? "(count)" : "(unknown error)";
    }
}
