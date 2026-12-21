#include "Mvalue.h"

// MDH@21DEC2026: CSV functions
Mvalue* MtoCSV(Mvalue* dataVal, Mvalue* optsValue);
Mvalue* MfromCSV(Mvalue* csvTextValue, Mvalue* optsValue);

Mvalue* MwriteCSV(Mvalue* filePathValue, Mvalue* dataVal, Mvalue* optsValue);
Mvalue* MreadCSV(Mvalue* filePathValue, Mvalue* optsValue);
