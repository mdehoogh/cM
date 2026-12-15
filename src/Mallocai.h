#include <stdlib.h>
#include <stdbool.h>

#include "Mmessage.h"

// MDH@26MAY2020: all variable-size allocation types should be negative, all fixed-size allocation types should be positive
//                to start with this should be used for the Mmalloc, Mcalloc, Mfree functions therefore the type is declared as signed char
//                but the type itself is always stored as unsigned char i.e. abs(type)

// MDH@14APR2020
// typedef unsigned t_count long long;

// MDH@13APR2020: we're going to keep histograms for each of the allocation type
//                we can make a union to distinguish between fixed size and variable size allocations
typedef struct{
    size_t class; // the 'id' of the allocation class
    unsigned long long count; // how many we have of this 'size'
}Mallocationsize;

/* MDH@11DEC2026: duplicate declaration
size_t getAllocationRecordSize(); */

typedef size_t GetValueSizeFunction(int8_t type,void* value,bool showValue);
typedef unsigned long long GetAllocCountFunction(int8_t type,void* value,bool showValue);

/*
// when dealing with a variable size allocation type, we're storing
typedef union{
    size_t size; // the size of any fixed size allocation type
    Mallocationsize* _allocationsizes;
}Mallocationsizeunion;
*/

// MDH@07MAY2020: it's a good idea to be able to keep a stack of occupied/free elements
//                unfortunately each Mallocationtype needs to have a fixed size as all the types are stored in the same structure
//                technically we could store all allocation marks in a separate single length structure, one for each of the allocation types
//                then we can give each allocation mark sequence the same number of marks
//                BUT we want to prevent a lot of shifting
typedef struct{
    unsigned long long occupied; // number of bytes occupied
    unsigned long long freed; // number of bytes freed
}Mallocationmark;

typedef struct{
    signed char type;
    /*
    unsigned long long mark_occupied; // marked number of bytes occupied
    unsigned long long mark_freed; // marked number of bytes freed
    */
    long long count; // counting up for fixed-size allocation, and down for variable-size allocation (so we can distinguish between them!!!)
    size_t size; // the size of each record
    Mallocationsize* _allocationsizes; // only used for variable-size allocations
    /*
    unsigned long long lastMarkIndex; // MDH@07MAY2020: the last mark index (which should be initialized to 0)
    Mallocationmark* _allocationmarks; // a single element to store the pointer to the allocation marks (at least one)
    */
}Mallocationtype;

// MDH@07JUN2020: if we allow Mfree to (p)relinquish ownership we do not need to actually cancel the ownership
//                additional advantage would be that we would still know who owned the pointer
//                NOTE that unowning a disowned pointer is typically prohibited because ownership should always be passed when disowned
typedef struct{
    uint16_t module:8; // the owner id (typically a function or a module itself)
    int16_t id:16; // MDH@21FEB2025: changed from uint16_t to int16_t to allow for negative ids to indicate global variables
    uint8_t global:1; // MDH@04JUN2020: can now be negative (to indicate module global owners that are allowed to persist)
		uint8_t level:4; // the subpointer level (by putting this first we can quickly create a dummy allocation owner at some nonzero level so the pointer won't be freed when we do not want to)
    uint8_t disowned:1; // whether or not it's a disowned allocation (so it can get a new owner)
    uint8_t freed:1; // MDH@07JUN2020: flag set by Mfree
    ///////uint8_t local:1; // MDH@21JUL2025: whether or not registered as a local
}Mallocationowner;

char const * const getModuleName(uint16_t module);

// a user can mark the allocation by calling Mmark() and using the returned position to unmark
// typically all unmark calls should unmark the most recent mark (otherwise an unmark is missing)
/* MDH@14JAN2023: probably not called from outside Malloc.*
long long addAllocation(Mallocationtypeowner allocationtypeowner); //signed char allocationType,Mallocationowner owner); // MDH@09APR2020: perhaps nitems should always be 1 somehow?????????
*/
// long long registerAllocation(char allocationType,size_t size,long long count);

/* MDH@11DEC2026: duplicate declaration
bool allocationRecordingInitialized(); */
/*
long long allocationmark();
long long unmarkallocation(long long mark);
void allocationreport(long long mark); // report on the current allocation status
void syncallocations();
*/
// MDH@15NOV2019: keeping track of the allocation counts and the allocation types
unsigned long long getNumberOfAllocationMarks(); // MDH@11MAY2020: expose the number of allocation marks
long long getNumberOfAllocationTypes();
long long* _getAllocationCounts();
Mallocationtype* _getAllocationTypes();

/* MDH@11DEC2026: duplicate declaration
bool resetAllocationManagement();*/

/* MDH@11DEC2026: duplicate declaration
size_t getNumberOfAllocations();
void reportNumberOfAllocations(char const * const prefix);
void reportAllocations(char* title,char* prefix);*/

long long getAllocationTypeOccupied(signed char allocationType,unsigned long long history);
long long getAllocationTypeFreed(signed char allocationType,unsigned long long history);
// MDH@11MAY2020: allow adding an allocation mark and dropping the oldest one
bool allocationMarkAdded();
bool oldestAllocationMarkDropped();

// changed to always use my Mmalloc, Mcalloc, Mfree unless a truely production version is intended
// i.e. replacing __ADEBUG__ by __PRODUCTION__ and changing the sign

// MDH@18MAY2020: for passing along (pointer) ownership DISOWNED and OWNED are introduced

Mallocationowner Msubowner(Mallocationowner owner,uint8_t level);

// MDH@11DEC2026: AI CORRECTED
#ifndef __PRODUCTION__

// --- DEBUG / MANAGED MEMORY MODE ---
size_t getAllocationRecordSize();
bool allocationRecordingInitialized();
unsigned long long getNumberOfAllocationMarks();
long long getNumberOfAllocationTypes();
long long* _getAllocationCounts();
Mallocationtype* _getAllocationTypes();
bool resetAllocationManagement();
size_t nulledAllocationsRemoved(bool verbose,bool veryverbose);
size_t getNumberOfAllocations();
void reportNumberOfAllocations(char const * const prefix);
void reportAllocations(char* title,char* prefix);
long long getAllocationTypeOccupied(signed char allocationType,unsigned long long history);
long long getAllocationTypeFreed(signed char allocationType,unsigned long long history);
bool allocationMarkAdded();
bool oldestAllocationMarkDropped();
long long * _getAllocationTypeSizes(char const * const types,unsigned long long *_numberOfAllocationTypes,long long *_numberOfAllocationMarks);
void outputAllocationTypeMarks(char* linePrefix);
void outputLocalAllocations();
void outputAllocationInfo(void* ptr);

unsigned long long getAllocationsRemembered();
unsigned long long getAllocationsFreed();
unsigned long long obtainAllocationStats(unsigned long long occupations[257],unsigned long long valuetypecounts[256],
	Mallocationsize* valuetypesizes[256],GetValueSizeFunction getValueSizeFunction,GetAllocCountFunction getAllocCountFunction,
	unsigned long long *offered,unsigned long long *refused,unsigned long long* consumed,unsigned long long* allocated_unmanaged,
	unsigned long long *allocationCount,
	unsigned long long *allocationsCounted);

int8_t Misfreed(void* ptr);
int8_t Misowned(void* ptr);
int8_t Misownedby(void* ptr,Mallocationowner owner);
int8_t Misdisowned(void* ptr);
void* Mmalloc(size_t size,long long count,signed char type,Mallocationowner owner);
void* Mcalloc(size_t size,long long count,signed char type,Mallocationowner owner);
void* Mrealloc(void* ptr,long long from_count,long long to_count,size_t size,signed char type);
void Mfree(void const * const ptr,long long count,signed char type,bool report);
void* Mowned(void* ptr,Mallocationowner owner);
void* Msubowned(void* ptr,uint8_t level);
void* Mownedby(void* ptr,Mallocationowner owner);
void* Mdisowned(void* ptr,Mallocationowner owner);

#define MALLOC(size,count,type,owner) Mmalloc((size),(count),(type),(owner))
#define CALLOC(size,count,type,owner) Mcalloc((size),(count),(type),(owner))
#define FREE(ptr,count,type) Mfree((void*)(ptr),(count),(type),false)
#define _FREE(ptr,count,type) Mfree((void*)(ptr),(count),(type),true)
#define REALLOC(ptr,from_count,to_count,size,type) Mrealloc((void*)(ptr),(from_count),(to_count),(size),(type))
#define DISOWNED(ptr,owner) Mdisowned((void*)(ptr),(owner))
#define OWNED(ptr,owner) Mowned((void*)(ptr),(owner))
#define SUBOWNED(ptr,level) Msubowned((void*)(ptr),(level))

#define DECLARE_OWNER(id) Mallocationowner owner=getOwner(id)

#else

#define DECLARE_OWNER(id) Mallocationowner owner = {0}; (void)owner

// --- PRODUCTION MODE (zero-overhead standaard C geheugenbeheer) ---
// (void)(owner) en (void)(type) voorkomen 'unused variable' warnings bij -Wall -Wextra!
#define MALLOC(size,count,type,owner) ((void)(type),(void)(owner),malloc((size_t)(size)*(size_t)(count)))
#define CALLOC(size,count,type,owner) ((void)(type),(void)(owner),calloc((size_t)(count),(size_t)(size)))
#define FREE(ptr,count,type) ((void)(count),(void)(type),free((void*)(ptr)))
#define _FREE(ptr,count,type) ((void)(count),(void)(type),free((void*)(ptr)))
#define REALLOC(ptr,from_count,to_count,size,type) ((void)(from_count),(void)(type),realloc((void*)(ptr),(size_t)(to_count)*(size_t)(size)))
#define DISOWNED(ptr,owner) ((void)(owner),(void*)(ptr))
#define OWNED(ptr,owner) ((void)(owner),(void*)(ptr))
#define SUBOWNED(ptr,level) ((void)(level),(void*)(ptr))

// quick fix for those calls to these functions (in M.c instead of actually calling the above functions)
// Vang ook rechtstreekse aanroepen van Mmalloc/Mfree/Mowned/Msubowner in M.c op!
#define Mmalloc(size,count,type,owner) MALLOC(size,count,type,owner)
#define Mcalloc(size,count,type,owner) CALLOC(size,count,type,owner)
#define Mrealloc(ptr,from_count,to_count,size,type) REALLOC(ptr,from_count,to_count,size,type)
#define Mfree(ptr,count,type,report) ((void)(report),FREE(ptr,count,type))
#define Mowned(ptr,owner) OWNED(ptr,owner)
#define Mdisowned(ptr,owner) DISOWNED(ptr,owner)
#define Msubowned(ptr,level) SUBOWNED(ptr,level)
#define Msubowner(owner,level) ((void)(level),(owner))
//#define Misfreed(ptr) ((void*)(ptr))

// Zero-overhead inline stubs voor eventuele overgebleven stats/init calls
static inline uint8_t Misfreed(void* ptr){return -1;}
static inline size_t getAllocationRecordSize(){return 0;}
static inline bool allocationRecordingInitialized(){return true;}
static inline bool resetAllocationManagement(){return true;}
static inline size_t getNumberOfAllocations(){return 0;}
static inline void reportNumberOfAllocations(char const * const prefix){(void)prefix;}
static inline void reportAllocations(char* title,char* prefix){(void)title;(void)prefix;}
static inline void outputAllocationTypeMarks(char* linePrefix){(void)linePrefix;}
static inline void outputLocalAllocations(){}
static inline int8_t Misowned(void const * ptr){(void)ptr;return -1;}
static inline int8_t Misownedby(void const * ptr,Mallocationowner owner){(void)ptr;(void)owner;return -1;}
static inline int8_t Misdisowned(void const * ptr){(void)ptr;return -1;}
static inline size_t nulledAllocationsRemoved(bool verbose,bool veryverbose){(void)verbose;(void)veryverbose;return 0;}
static inline long long* _getAllocationTypeSizes(char const * const types,unsigned long long *_numberOfAllocationTypes,long long *_numberOfAllocationMarks){
    (void)types;
    if(_numberOfAllocationTypes)*_numberOfAllocationTypes=0;
    if(_numberOfAllocationMarks)*_numberOfAllocationMarks=0;
    return NULL;
}
static inline unsigned long long obtainAllocationStats(
    unsigned long long occupations[257], unsigned long long valuetypecounts[256],
    Mallocationsize* valuetypesizes[256], GetValueSizeFunction getValueSizeFunction,
    GetAllocCountFunction getAllocCountFunction, unsigned long long *offered,
    unsigned long long *refused, unsigned long long *consumed,
    unsigned long long *allocated_unmanaged, unsigned long long *allocationCount,
    unsigned long long *allocationsCounted){
    (void)getValueSizeFunction; (void)getAllocCountFunction;
    if(occupations)memset(occupations,0,257*sizeof(unsigned long long));
    if(valuetypecounts)memset(valuetypecounts,0,256*sizeof(unsigned long long));
    if(valuetypesizes)memset(valuetypesizes,0,256*sizeof(Mallocationsize*));
    if(offered)*offered=0;
    if(refused)*refused=0;
    if(consumed)*consumed=0;
    if(allocated_unmanaged)*allocated_unmanaged=0;
    if(allocationCount)*allocationCount=0;
    if(allocationsCounted)*allocationsCounted=0;
    return 0;
}

static inline void outputAllocationInfo(void* ptr){(void)ptr;}

#endif

// Deze shortcuts werken nu in BEIDE modi identiek!
#define MALLOC_1(size,type,owner) MALLOC(size,1,type,owner)
#define CALLOC_1(size,type,owner) CALLOC(size,1,type,owner)
#define FREE_1(ptr,type) FREE(ptr,1,type)
#define _FREE_1(ptr,type) _FREE(ptr,1,type)
#define FREE_DISOWNED(ptr,count,type,owner) FREE((DISOWNED(ptr,owner)),count,type)
#define _FREE_DISOWNED(ptr,count,type,owner) _FREE((DISOWNED(ptr,owner)),count,type)
#define FREE_DISOWNED_1(ptr,type,owner) FREE_1((DISOWNED(ptr,owner)),type)
#define _FREE_DISOWNED_1(ptr,type,owner) _FREE_1((DISOWNED(ptr,owner)),type)
/* replacing:
#ifndef __PRODUCTION__
unsigned long long getAllocationsRemembered();
unsigned long long getAllocationsFreed();
unsigned long long obtainAllocationStats(unsigned long long occupations[257],unsigned long long valuetypecounts[256],
	Mallocationsize* valuetypesizes[256],GetValueSizeFunction getValueSizeFunction,GetAllocCountFunction getAllocCountFunction,
	unsigned long long *offered,unsigned long long *refused,unsigned long long* consumed,unsigned long long* allocated_unmanaged,
	unsigned long long *allocationCount,
	unsigned long long *allocationsCounted);

// MDH@22MAY2020: the structure used for indicating allocation ownership allowing for a total of 1022 modules (with 0 being the program module), and 2^20-1 function lines per module
bool Misowned(void* ptr);
bool Misownedby(void* ptr,Mallocationowner owner);
bool Misdisowned(void* ptr);
void* Mmalloc(size_t size,long long count,signed char type,Mallocationowner owner);
void* Mcalloc(size_t size,long long count,signed char type,Mallocationowner owner);
void* Mrealloc(void* ptr,long long from_count,long long to_count,size_t size,signed char type); // MDH@26MAY2020 from now on only to be used to reallocate variable-size types (with negative type)
void Mfree(void const * const ptr,long long count,signed char type,bool report); // releasing a single item of a fixed size allocation type
// I think we need these ones in here as well or otherwise pointer addresses are cut down to int values
void* Mowned(void* ptr,Mallocationowner owner);
void* Msubowned(void* ptr,uint8_t level);
void* Mownedby(void* ptr,Mallocationowner owner);
void* Mdisowned(void* ptr,Mallocationowner owner);

// use the substitutes
#define MALLOC(size,count,type,owner) Mmalloc((size),(count),(type),(owner))
#define CALLOC(size,count,type,owner) Mcalloc((size),(count),(type),(owner))
#define FREE(ptr,count,type) Mfree((ptr),(count),(type),false)
#define _FREE(ptr,count,type) Mfree((ptr),(count),(type),true)
#define REALLOC(ptr,from_count,to_count,size,type) Mrealloc((ptr),(from_count),(to_count),(size),(type))
#define DISOWNED(ptr,owner) Mdisowned((ptr),(owner))
#define OWNED(ptr,owner) Mowned((ptr),(owner))
#define SUBOWNED(ptr,level) Msubowned((ptr),(level))
// MDH@11DEC2026: using a different owner macro depending on production or development mode...
// TODO: replace in all functions by DECLARE_OWNER(id)!!!!!!
#define DECLARE_OWNER(id) Mallocationowner owner=getOwner(id)
#else
#define DECLARE_OWNER(id) ((void)0)
// use the system methods
// MDH@11DEC2026: AI CORRECTED
#define MALLOC(size,count,type,owner) unmanaged_malloc((size)*(count))
#define CALLOC(size,count,type,owner) unmanaged_calloc((count),(size))

#define _FREE(ptr,count,type) unmanaged_free(ptr)
#define FREE(ptr,count,type) unmanaged_free(ptr)
#define REALLOC(ptr,from_nitems,to_nitems,size,type) unmanaged_realloc((ptr),(from_nitems)*(size),(to_nitems)*(size))
#define DISOWNED(ptr,owner) (ptr)
#define OWNED(ptr,owner) (ptr)
#define SUBOWNED(ptr,level) (ptr)
#endif

// some shortcuts
#define MALLOC_1(size,type,owner) MALLOC(size,1,type,owner)
#define CALLOC_1(size,type,owner) CALLOC(size,1,type,owner)
#define FREE_1(ptr,type) FREE(ptr,1,type)
#define _FREE_1(ptr,type) _FREE(ptr,1,type)
#define FREE_DISOWNED(ptr,count,type,owner) FREE((DISOWNED(ptr,owner)),count,type)
#define _FREE_DISOWNED(ptr,count,type,owner) _FREE((DISOWNED(ptr,owner)),count,type)
#define FREE_DISOWNED_1(ptr,type,owner) FREE_1((DISOWNED(ptr,owner)),type)
#define _FREE_DISOWNED_1(ptr,type,owner) _FREE_1((DISOWNED(ptr,owner)),type)
*/

// MDH@04MAY2020: asking for the allocation type sizes
// MDH@07MAY2020: we could pass back all the allocation values of all the marks
typedef struct{
    // char type; // we'll be storing the type in the first element of sizes!!!!
    unsigned long long sizes[1]; // at least one size being returned
}Mallocationtypesize;

// for requesting some or all allocation type sizes
//long long * _getAllocationTypeSizes(char const * const types,unsigned long long *_numberOfAllocationTypes,long long *_numberOfAllocationMarks);

void outputAllocationTypeMarks(char* linePrefix);

void outputLocalAllocations();
