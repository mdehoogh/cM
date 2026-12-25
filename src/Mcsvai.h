#include "Mjsonai.h"

// MDH@25DEC2026: also used in M.c
bool mValueToDouble(Mvalue* val, double* out);
const char* getMapStringOption(Mmap* map, const char* key, const char* fallback, Mstring** outOwned, Mallocationowner owner);
bool getMapBoolOption(Mmap* map, const char* key, bool fallback);

// MDH@21DEC2026: CSV functions
Mvalue* MtoCSV(Mvalue* dataVal, Mvalue* optsValue);
Mvalue* MfromCSV(Mvalue* csvTextValue, Mvalue* optsValue);

Mvalue* MwriteCSV(Mvalue* filePathValue, Mvalue* dataVal, Mvalue* optsValue);
Mvalue* MreadCSV(Mvalue* filePathValue, Mvalue* optsValue);
