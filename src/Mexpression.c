#include "Mexpression.h"

#include <limits.h>

// MDH@05DEC2020: replaced by Mtoken.h/c in v0.1.5
extern unsigned long long M_MODULE_DEBUGGING;
#ifndef __PRODUCTION__
static Mallocationowner getOwner(uint16_t id){return (Mallocationowner){MI_TOKEN,id};}
#endif
extern char const * const M_ERROR_PREFIX;
extern char const * const M_BUG_PREFIX;

// MDH@11JUN2020: always call free_token on disowned tokens
Mtoken* owned_token(Mtoken* _token,Mallocationowner owner_token){
	if(NULL==_token)return NULL;
	owned_token(_token->next,owner_token);
	owned_string(_token->text,Msubowner(owner_token,1));
	return OWNED(_token,owner_token);
}
Mtoken* disowned_token(Mtoken* _token,Mallocationowner owner_token){
	if(NULL==_token)return NULL;
	disowned_token(_token->next,owner_token);
	disowned_string(_token->text,Msubowner(owner_token,1));
	return DISOWNED(_token,owner_token);
}
void free_token(Mtoken* _token/*,Mallocationowner owner*/){
	// MDH@19MAY2020: we can free it only when we own it
	if(NULL==_token)return;
	if(_token->next!=NULL){free_token(_token->next/*,owner*/);_token->next=NULL;}
	if(_token->text!=NULL){
		if(amVerboseDebugging())output("Freeing token '%s'.\n",string(_token->text));
		free_string(_token->text/*,owner*/);_token->text=NULL;
	}
	FREE_1(_token,'O'/*,owner*/);
}
/**
 * @brief returns two bitsflags set when the token and the token text in \p token are not owned by \p owner_token
 * @details bit 0 is set when the token itself is not owned by \p owner_token, bit 1 when the token text is not owned by \p owner_token
 * @param _token
 * @param owner_token
 * @return size_t 0=neither token nor token text not owned 1=only token not owned 2=only token text not owned, 3=both token and token text not owned
 */
size_t checkToken(Mtoken const * const _token,Mallocationowner owner_token){
	size_t notowned=0;
	if(token!=NULL){
		if(!Misowned(token,owner_token))notowned=1;
		if(token->text!=NULL&&!Misownedby(token->text,owner_token))notowned+=2;
	}
	return notowned;
}

Mtoken* __token(){DECLARE_OWNER(__LINE__);
	return disowned_token(CALLOC_1(sizeof(Mtoken),'O',owner),owner);
}

// MDH@23JUN2020: we might want to change the way we store the number of significant token characters in the future
//				will return a negative value if _token is undefined
size_t getTokenSignificantCharacterCount(Mtoken const * const token){
	if(token!=NULL)return token->significantCharacterCount;
	q2outputBug("Can't return the number of significant characters of an undefined token.");
	return SIZE_T_MAX; // which is the best value to return to indicate invalid input
}
bool setTokenSignificantCharacterCount(Mtoken * const token,size_t significantCharacterCount){
	if(token!=NULL){
		token->significantCharacterCount=significantCharacterCount;
		return(token->significantCharacterCount==significantCharacterCount);
	}
	q2outputBug("Can't set the number of significant characters of an undefined token.");
	return false;
}

// a lot of times we're doing the following with the significant character counts
char* _getSignificantTokenCharacters(Mtoken const * const token){
	return(token!=NULL?_stringstart(token->text,token->significantCharacterCount):NULL);
}
Mstring* _getSignificantTokenText(Mtoken const * const token){
	return(token!=NULL?_stringCopy(token->text,token->significantCharacterCount):NULL);
}
Mstring* _getTokenText(Mtoken const * const token){
	return(token!=NULL?_stringCopy(token->text,0):NULL);
}
bool isTokenUnfinished(Mtoken const * const token){
	if(token!=NULL)return(token->significantCharacterCount==0);
	q2outputBug("Can't determine whether an undefined token is unfinished.");
	return false;
}
bool isTokenFinished(Mtoken const * const token){
	if(token!=NULL)return(token->significantCharacterCount>0);
	q2outputBug("Can't determine whether an undefined token is finished.");
	return false;
}
void finishToken(Mtoken * const token){
	if(token!=NULL){
		token->significantCharacterCount=string_length(token->text);
		logToOutputFile("Token '%s' finished!",string(token->text));
	}
	else q2outputBug("Can't finish an undefined token.");
}
void unfinishToken(Mtoken * const token){
	if(token!=NULL)token->significantCharacterCount=0;
	else q2outputBug("Can't finish an undefined token.");
}

uint8_t compareTokens(Mtoken const * const token1,Mtoken const * const token2){
	assert(token1!=NULL&&token2!=NULL);
	uint16_t result=0;
	if(token1->type!=token2->type)result|=1;
	if(token1->significantCharacterCount!=token2->significantCharacterCount)result|=2;
	if(token1->offset!=token2->offset)result|=4;
	if(token1->position!=token2->position)result|=8;
	if(!string_equal(token1->text,token2->text))result|=16;
	if(token1->argument!=token2->argument)result|=32;
	if(token1->envid!=token2->envid)result|=64;
	if(token1->element!=token2->element)result|=128;
	return result;
}
