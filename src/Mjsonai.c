#include "Mjsonai.h"
#include <ctype.h>
#include <locale.h>

extern unsigned long long M_MODULE_DEBUGGING;
extern const char * const M_ERROR_PREFIX;

extern long long M_TRUE;
extern long long M_FALSE;
extern long long M_LL_INVALID;

#ifndef __PRODUCTION__
static Mallocationowner getOwner(uint16_t id) { return (Mallocationowner){MI_JSONAI, id}; }
#endif

typedef struct {
	const char* src;
	size_t pos;
	size_t len;
	bool hasError;
} MJsonParser;

static void jsonSkipWhitespace(MJsonParser* p) {
	while (p->pos < p->len) {
		char c = p->src[p->pos];
		if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
			p->pos++;
		} else {
			break;
		}
	}
}

static Mvalue* jsonParseValue(MJsonParser* p, Mallocationowner owner);

static int hexDigitValue(char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
	if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
	return -1;
}

static bool parseHex4(MJsonParser* p, uint32_t* out) {
	if (p->pos + 4 > p->len) return false;
	uint32_t val = 0;
	for (int i = 0; i < 4; i++) {
		int d = hexDigitValue(p->src[p->pos + i]);
		if (d < 0) return false;
		val = (val << 4) | (uint32_t)d;
	}
	p->pos += 4;
	*out = val;
	return true;
}

static void appendUtf8Codepoint(Mstring** strPtr, uint32_t cp) {
	if (cp <= 0x7F) {
		*strPtr = string_append_char(*strPtr, (char)cp);
	} else if (cp <= 0x7FF) {
		*strPtr = string_append_char(*strPtr, (char)(0xC0 | ((cp >> 6) & 0x1F)));
		*strPtr = string_append_char(*strPtr, (char)(0x80 | (cp & 0x3F)));
	} else if (cp <= 0xFFFF) {
		if (cp >= 0xD800 && cp <= 0xDFFF) {
			cp = 0xFFFD; // ongeldige losse surrogate -> '?' replacement char
		}
		*strPtr = string_append_char(*strPtr, (char)(0xE0 | ((cp >> 12) & 0x0F)));
		*strPtr = string_append_char(*strPtr, (char)(0x80 | ((cp >> 6) & 0x3F)));
		*strPtr = string_append_char(*strPtr, (char)(0x80 | (cp & 0x3F)));
	} else if (cp <= 0x10FFFF) {
		*strPtr = string_append_char(*strPtr, (char)(0xF0 | ((cp >> 18) & 0x07)));
		*strPtr = string_append_char(*strPtr, (char)(0x80 | ((cp >> 12) & 0x3F)));
		*strPtr = string_append_char(*strPtr, (char)(0x80 | ((cp >> 6) & 0x3F)));
		*strPtr = string_append_char(*strPtr, (char)(0x80 | (cp & 0x3F)));
	}
}

// In jsonParseRawString: start de Mstring direct met het quote-karakter (bijv. '"') voor Mtext.presuffix!
static Mstring* jsonParseRawString(MJsonParser* p, char prefixQuote, Mallocationowner owner) {
	if (p->pos >= p->len || p->src[p->pos] != '"') {
		p->hasError = true;
		return NULL;
	}
	p->pos++; // sla openingsquote '"' over

	Mstring* _str = owned_string(__string(), owner);
	if (_str == NULL) {
		p->hasError = true;
		return NULL;
	}
	if(prefixQuote)_str=string_append_char(_str,prefixQuote);

	while (p->pos < p->len) {
		char c = p->src[p->pos++];
		if (c == '"') {
			return _str;
		}
		if (c == '\\') {
			if (p->pos >= p->len) {
				p->hasError = true;
				FREE_STRING(_str, owner);
				return NULL;
			}
			char esc = p->src[p->pos++];
			switch (esc) {
				case '"':  _str = string_append_char(_str, '"');  break;
				case '\\': _str = string_append_char(_str, '\\'); break;
				case '/':  _str = string_append_char(_str, '/');  break;
				case 'b':  _str = string_append_char(_str, '\b'); break;
				case 'f':  _str = string_append_char(_str, '\f'); break;
				case 'n':  _str = string_append_char(_str, '\n'); break;
				case 'r':  _str = string_append_char(_str, '\r'); break;
				case 't':  _str = string_append_char(_str, '\t'); break;
				case 'u': {
					uint32_t cp = 0;
					if (!parseHex4(p, &cp)) {
						p->hasError = true;
						FREE_STRING(_str, owner);
						return NULL;
					}
					if (cp >= 0xD800 && cp <= 0xDBFF && p->pos + 2 <= p->len &&
					    p->src[p->pos] == '\\' && p->src[p->pos + 1] == 'u') {
						p->pos += 2;
						uint32_t low = 0;
						if (parseHex4(p, &low) && low >= 0xDC00 && low <= 0xDFFF) {
							cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
						}
					}
					appendUtf8Codepoint(&_str, cp);
					break;
				}
				default:
					p->hasError = true;
					FREE_STRING(_str, owner);
					return NULL;
			}
		} else {
			_str = string_append_char(_str, c);
		}
	}

	p->hasError = true;
	FREE_STRING(_str, owner);
	return NULL;
}

static Mvalue* jsonParseNumber(MJsonParser* p, Mallocationowner owner) {
	size_t start = p->pos;
	bool isDecimal = false;

	if (p->pos < p->len && p->src[p->pos] == '-') p->pos++;

	if (p->pos >= p->len || !isdigit((unsigned char)p->src[p->pos])) {
		p->hasError = true;
		return NULL;
	}
	if (p->src[p->pos] == '0') {
		p->pos++;
	} else {
		while (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) p->pos++;
	}

	if (p->pos < p->len && p->src[p->pos] == '.') {
		isDecimal = true;
		p->pos++;
		if (p->pos >= p->len || !isdigit((unsigned char)p->src[p->pos])) {
			p->hasError = true;
			return NULL;
		}
		while (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) p->pos++;
	}

	if (p->pos < p->len && (p->src[p->pos] == 'e' || p->src[p->pos] == 'E')) {
		isDecimal = true;
		p->pos++;
		if (p->pos < p->len && (p->src[p->pos] == '+' || p->src[p->pos] == '-')) p->pos++;
		if (p->pos >= p->len || !isdigit((unsigned char)p->src[p->pos])) {
			p->hasError = true;
			return NULL;
		}
		while (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) p->pos++;
	}

	size_t numLen = p->pos - start;
	char* numBuf = (char*)malloc(numLen + 1);
	if (numBuf == NULL) {
		p->hasError = true;
		return NULL;
	}
	memcpy(numBuf, p->src + start, numLen);
	numBuf[numLen] = '\0';

	Mvalue* result = NULL;
	if (isDecimal) {
		// Niet-geheel getal -> standaard VT_DECIMAL (Mdecimal)
		Mdecimal* _dec = _getTextDecimal(numBuf, 0, NULL);
		if (_dec != NULL && !mpd_isnan(_dec->mpd)) {
			result = _getValueOfDecimal(_dec);
		} else {
			if (_dec != NULL) free_decimal(_dec);
			char* endPtr = NULL;
			long double ld = strtold(numBuf, &endPtr);
			if (endPtr != numBuf) {
				result = _getFloatValue(ld);
			} else {
				p->hasError = true;
			}
		}
	} else {
		// Geheel getal -> VT_INTEGER als het in long long past (en != NAI), anders VT_BIGINTEGER
		Mbiginteger* _bi = owned_biginteger(__biginteger(), owner);
		if (_bi != NULL && mp_read_radix(MP_INT_POINTER(_bi), numBuf, 10) == MP_OKAY) {
			if (mp_cmp(MP_INT_POINTER(_bi), MP_INT_POINTER(getBigintegerLLMin())) != MP_LT &&
			    mp_cmp(MP_INT_POINTER(_bi), MP_INT_POINTER(getBigintegerLLMax())) != MP_GT) {
				long long ll = mp_get_i64(MP_INT_POINTER(_bi));
				FREE_BIGINTEGER(_bi, owner);
				result = _getIntegerValue(ll);
			} else {
				result = _getValueOfBiginteger(disowned_biginteger(_bi, owner));
			}
		} else {
			if (_bi != NULL) FREE_BIGINTEGER(_bi, owner);
			p->hasError = true;
		}
	}

	free(numBuf);
	return result;
}

static Mvalue* jsonParseArray(MJsonParser* p, Mallocationowner owner) {
	p->pos++; // sla '[' over
	Mlist* _list = owned_list(__list("fromJSON"), owner);
	if (_list == NULL) {
		p->hasError = true;
		return NULL;
	}

	jsonSkipWhitespace(p);
	if (p->pos < p->len && p->src[p->pos] == ']') {
		p->pos++;
		return _getValueOfList(disowned_list(_list, owner));
	}

	unsigned long long idx = 1;
	while (p->pos < p->len) {
		Mvalue* elem = jsonParseValue(p, owner);
		if (p->hasError) {
			FREE_LIST(_list, owner);
			return NULL;
		}
		if (appendedToList(_list, owner, elem, idx++) <= 0) {
			p->hasError = true;
			FREE_LIST(_list, owner);
			return NULL;
		}

		jsonSkipWhitespace(p);
		if (p->pos < p->len && p->src[p->pos] == ',') {
			p->pos++;
			jsonSkipWhitespace(p);
		} else if (p->pos < p->len && p->src[p->pos] == ']') {
			p->pos++;
			return _getValueOfList(disowned_list(_list, owner));
		} else {
			p->hasError = true;
			FREE_LIST(_list, owner);
			return NULL;
		}
	}

	p->hasError = true;
	FREE_LIST(_list, owner);
	return NULL;
}

static Mvalue* jsonParseObject(MJsonParser* p, Mallocationowner owner) {
	p->pos++; // sla '{' over
	Mmap* _map = owned_map(__map("fromJSON"), owner);
	if (_map == NULL) {
		p->hasError = true;
		return NULL;
	}

	jsonSkipWhitespace(p);
	if (p->pos < p->len && p->src[p->pos] == '}') {
		p->pos++;
		return _getValueOfMap(disowned_map(_map, owner));
	}

	while (p->pos < p->len) {
		jsonSkipWhitespace(p);
		Mstring* _key = jsonParseRawString(p, '\0', owner);
		if (_key == NULL) {
			FREE_MAP(_map, owner);
			return NULL;
		}

		jsonSkipWhitespace(p);
		if (p->pos >= p->len || p->src[p->pos] != ':') {
			p->hasError = true;
			FREE_STRING(_key, owner);
			FREE_MAP(_map, owner);
			return NULL;
		}
		p->pos++; // sla ':' over

		Mvalue* val = jsonParseValue(p, owner);
		if (p->hasError) {
			FREE_STRING(_key, owner);
			FREE_MAP(_map, owner);
			return NULL;
		}

		if (appendedToMap(_map, owner, string(_key), val) != M_TRUE) {
			p->hasError = true;
			FREE_STRING(_key, owner);
			FREE_MAP(_map, owner);
			return NULL;
		}
		FREE_STRING(_key, owner);

		jsonSkipWhitespace(p);
		if (p->pos < p->len && p->src[p->pos] == ',') {
			p->pos++;
		} else if (p->pos < p->len && p->src[p->pos] == '}') {
			p->pos++;
			return _getValueOfMap(disowned_map(_map, owner));
		} else {
			p->hasError = true;
			FREE_MAP(_map, owner);
			return NULL;
		}
	}

	p->hasError = true;
	FREE_MAP(_map, owner);
	return NULL;
}

static Mvalue* jsonParseValue(MJsonParser* p, Mallocationowner owner) {
	jsonSkipWhitespace(p);
	if (p->pos >= p->len) {
		p->hasError = true;
		return NULL;
	}

	char c = p->src[p->pos];
	if (c == '{') return jsonParseObject(p, owner);
	if (c == '[') return jsonParseArray(p, owner);
	if (c == '"') {
		Mstring* _s = jsonParseRawString(p, '\'', owner); // parse with single quote (since JSON itself uses double quotes)
		if (_s == NULL) return NULL;
		Mvalue* tv = _getTextValue(string(_s));
		FREE_STRING(_s, owner);
		return tv;
	}
	if (c == 't' && p->pos + 4 <= p->len && strncmp(p->src + p->pos, "true", 4) == 0) {
		p->pos += 4;
		return _getIntegerValue(1);
	}
	if (c == 'f' && p->pos + 5 <= p->len && strncmp(p->src + p->pos, "false", 5) == 0) {
		p->pos += 5;
		return _getIntegerValue(0);
	}
	if (c == 'n' && p->pos + 4 <= p->len && strncmp(p->src + p->pos, "null", 4) == 0) {
		p->pos += 4;
		return _getUndefinedValue();
	}
	if (c == '-' || isdigit((unsigned char)c)) {
		return jsonParseNumber(p, owner);
	}

	p->hasError = true;
	return NULL;
}

/**
 * @brief M builtin: fromJSON(text) -> Mvalue*
 */
Mvalue* MfromJSON(Mvalue* jsonTextValue) {
	DECLARE_OWNER(__LINE__);
	if (jsonTextValue == NULL || jsonTextValue->type != VT_TEXT || jsonTextValue->value._text == NULL) {
		q2outputError("fromJSON() verwacht een tekstwaarde (JSON-string).");
		return NULL;
	}

	char* oldLocale = setlocale(LC_NUMERIC, NULL);
	char* savedLocale = oldLocale ? strdup(oldLocale) : NULL;
	setlocale(LC_NUMERIC, "C");

	const char* raw = (const char*)jsonTextValue->value._text->_c;
	MJsonParser parser = { .src = raw, .pos = 0, .len = strlen(raw), .hasError = false };

	Mvalue* result = jsonParseValue(&parser, owner);
	jsonSkipWhitespace(&parser);

	if (parser.hasError || parser.pos != parser.len) {
		q2outputMessage(M_ERROR_PREFIX, "Ongeldige JSON rond positie %zu.\n", parser.pos);
		result = NULL;
	}

	if (savedLocale != NULL) {
		setlocale(LC_NUMERIC, savedLocale);
		free(savedLocale);
	}
	return result;
}

static void jsonAppendEscapedString(Mstring** outPtr, const char* s) {
	*outPtr = string_append_char(*outPtr, '"');
	if (s != NULL) {
		for (const unsigned char* p = (const unsigned char*)s; *p != '\0'; p++) {
			unsigned char c = *p;
			switch (c) {
				case '"':  *outPtr = string_append(*outPtr, "\\\""); break;
				case '\\': *outPtr = string_append(*outPtr, "\\\\"); break;
				case '\b': *outPtr = string_append(*outPtr, "\\b");  break;
				case '\f': *outPtr = string_append(*outPtr, "\\f");  break;
				case '\n': *outPtr = string_append(*outPtr, "\\n");  break;
				case '\r': *outPtr = string_append(*outPtr, "\\r");  break;
				case '\t': *outPtr = string_append(*outPtr, "\\t");  break;
				default:
					if (c < 0x20) {
						char buf[8];
						snprintf(buf, sizeof(buf), "\\u%04x", c);
						*outPtr = string_append(*outPtr, buf);
					} else {
						*outPtr = string_append_char(*outPtr, (char)c);
					}
					break;
			}
		}
	}
	*outPtr = string_append_char(*outPtr, '"');
}

static bool jsonSerializeValue(Mstring** outPtr, Mvalue* val, Mallocationowner owner) {
	if (val == NULL || val->type == VT_UNDEFINED) {
		*outPtr = string_append(*outPtr, "null");
		return true;
	}

	switch (val->type) {
		case VT_INTEGER: {
			if (val->value._integer == NULL || val->value._integer->ll == LLONG_MIN) { // NAI -> null
				*outPtr = string_append(*outPtr, "null");
			} else {
				char buf[32];
				snprintf(buf, sizeof(buf), "%lld", val->value._integer->ll);
				*outPtr = string_append(*outPtr, buf);
			}
			return true;
		}
		case VT_BIGINTEGER: {
			if (val->value._biginteger == NULL) {
				*outPtr = string_append(*outPtr, "null");
				return true;
			}
			int radixSize = 0;
			if (mp_radix_size(MP_INT_POINTER(val->value._biginteger), 10, &radixSize) == MP_OKAY && radixSize > 0) {
				char* buf = (char*)malloc((size_t)radixSize);
				if (buf != NULL) {
					mp_to_radix(MP_INT_POINTER(val->value._biginteger), buf, (size_t)radixSize, NULL, 10);
					*outPtr = string_append(*outPtr, buf);
					free(buf);
					return true;
				}
			}
			return false;
		}
		case VT_DECIMAL: {
			if (val->value._decimal == NULL) {
				*outPtr = string_append(*outPtr, "null");
				return true;
			}
			Mstring* _dt = owned_string(_getDecimalText(val->value._decimal, false), owner);
			if (_dt != NULL) {
				*outPtr = string_append(*outPtr, string(_dt));
				FREE_STRING(_dt, owner);
				return true;
			}
			return false;
		}
		case VT_RATIONAL: {
			if (val->value._rational == NULL) {
				*outPtr = string_append(*outPtr, "null");
				return true;
			}
			Mdecimal* _dec = _getRationalDecimal(val->value._rational, NULL);
			if (_dec != NULL) {
				Mstring* _dt = owned_string(_getDecimalText(_dec, false), owner);
				free_decimal(_dec);
				if (_dt != NULL) {
					*outPtr = string_append(*outPtr, string(_dt));
					FREE_STRING(_dt, owner);
					return true;
				}
			}
			return false;
		}
		case VT_FLOAT: {
			if (val->value._float == NULL || isnan(val->value._float->ld) || isinf(val->value._float->ld)) {
				*outPtr = string_append(*outPtr, "null");
			} else {
				char buf[64];
				snprintf(buf, sizeof(buf), "%.17Lg", val->value._float->ld);
				*outPtr = string_append(*outPtr, buf);
			}
			return true;
		}
		case VT_TEXT: {
			const char* txt = (val->value._text != NULL) ? (const char*)val->value._text->_c : "";
			jsonAppendEscapedString(outPtr, txt);
			return true;
		}
		case VT_LIST:
		case VT_ARRAY: {
			*outPtr = string_append_char(*outPtr, '[');
			Miterator it = (val->type == VT_LIST)
				? getListiterator(val->value._list)
				: getArrayiterator(val->value._array);
			bool first = true;
			while (iter_nextindex(&it)) {
				if (!first) *outPtr = string_append_char(*outPtr, ',');
				first = false;
				if (!jsonSerializeValue(outPtr, iter_next(&it), owner)) return false;
			}
			*outPtr = string_append_char(*outPtr, ']');
			return true;
		}
		case VT_MAP: {
			*outPtr = string_append_char(*outPtr, '{');
			Mmap* m = val->value._map;
			bool first = true;
			if (m != NULL) {
				Mmapelement* el = m->_first;
				while (el != NULL) {
					if (!first) *outPtr = string_append_char(*outPtr, ',');
					first = false;
					jsonAppendEscapedString(outPtr, (const char*)el->_variable->_name->chars);
					*outPtr = string_append_char(*outPtr, ':');
					if (!jsonSerializeValue(outPtr, el->_variable->_value, owner)) return false;
					el = el->_next;
				}
			}
			*outPtr = string_append_char(*outPtr, '}');
			return true;
		}
		default:
			*outPtr = string_append(*outPtr, "null");
			return true;
	}
}

/**
 * @brief M builtin: toJSON(value) -> Mvalue* (VT_TEXT)
 */
Mvalue* MtoJSON(Mvalue* val) {
	DECLARE_OWNER(__LINE__);
	char* oldLocale = setlocale(LC_NUMERIC, NULL);
	char* savedLocale = oldLocale ? strdup(oldLocale) : NULL;
	setlocale(LC_NUMERIC, "C");

	Mstring* _out = owned_string(_getString("'"), owner);
	Mvalue* res = NULL;
	if (_out != NULL) {
		if (jsonSerializeValue(&_out, val, owner)) {
			res = _getTextValue(string(_out));
		} else {
			q2outputError("toJSON() kon de waarde niet naar JSON omzetten.");
		}
		FREE_STRING(_out, owner);
	}

	if (savedLocale != NULL) {
		setlocale(LC_NUMERIC, savedLocale);
		free(savedLocale);
	}
	return res;
}

/**
 * @brief M builtin: readJSON(filePath) -> Mvalue*
 * @details Leest een UTF-8 JSON-bestand van schijf en parset het naar een Mvalue*.
 */
Mvalue* MreadJSON(Mvalue* filePathValue) {
	DECLARE_OWNER(__LINE__);
	if (filePathValue == NULL || filePathValue->type != VT_TEXT || filePathValue->value._text == NULL) {
		q2outputError("readJSON() verwacht een bestandspad als tekst.");
		return NULL;
	}

	const char* path = (const char*)filePathValue->value._text->_c;
	FILE* fp = fopen(path, "rb");
	if (fp == NULL) {
		q2outputMessage(M_ERROR_PREFIX, "readJSON() kon bestand '%s' niet openen.\n", path);
		return NULL;
	}

	if (fseek(fp, 0, SEEK_END) != 0) {
		fclose(fp);
		q2outputMessage(M_ERROR_PREFIX, "readJSON() kon de grootte van '%s' niet bepalen.\n", path);
		return NULL;
	}
	long fileSize = ftell(fp);
	if (fileSize < 0) {
		fclose(fp);
		q2outputMessage(M_ERROR_PREFIX, "readJSON() fout bij uitlezen bestandsgrootte van '%s'.\n", path);
		return NULL;
	}
	rewind(fp);

	char* buf = (char*)malloc((size_t)fileSize + 1);
	if (buf == NULL) {
		fclose(fp);
		q2outputError("readJSON(): onvoldoende geheugen om bestand te laden.");
		return NULL;
	}

	size_t bytesRead = fread(buf, 1, (size_t)fileSize, fp);
	fclose(fp);
	buf[bytesRead] = '\0';

	// Sla eventuele UTF-8 BOM (EF BB BF) over
	const char* raw = buf;
	if (bytesRead >= 3 &&
	    (unsigned char)raw[0] == 0xEF &&
	    (unsigned char)raw[1] == 0xBB &&
	    (unsigned char)raw[2] == 0xBF) {
		raw += 3;
	}

	char* oldLocale = setlocale(LC_NUMERIC, NULL);
	char* savedLocale = oldLocale ? strdup(oldLocale) : NULL;
	setlocale(LC_NUMERIC, "C");

	MJsonParser parser = { .src = raw, .pos = 0, .len = strlen(raw), .hasError = false };
	Mvalue* result = jsonParseValue(&parser, owner);
	jsonSkipWhitespace(&parser);

	if (parser.hasError || parser.pos != parser.len) {
		q2outputMessage(M_ERROR_PREFIX, "Ongeldige JSON in '%s' rond positie %zu.\n", path, parser.pos);
		result = NULL;
	}

	if (savedLocale != NULL) {
		setlocale(LC_NUMERIC, savedLocale);
		free(savedLocale);
	}
	free(buf);
	return result;
}

/**
 * @brief M builtin: writeJSON(filePath, value) -> Mvalue* (VT_INTEGER: 1 bij succes, 0 bij fout)
 * @details Serialiseert een Mvalue* naar JSON en schrijft dit naar bestand \p filePathValue.
 */
Mvalue* MwriteJSON(Mvalue* filePathValue, Mvalue* val) {
	DECLARE_OWNER(__LINE__);
	if (filePathValue == NULL || filePathValue->type != VT_TEXT || filePathValue->value._text == NULL) {
		q2outputError("writeJSON() verwacht als eerste argument een bestandspad als tekst.");
		return _getIntegerValue(0);
	}

	const char* path = (const char*)filePathValue->value._text->_c;

	char* oldLocale = setlocale(LC_NUMERIC, NULL);
	char* savedLocale = oldLocale ? strdup(oldLocale) : NULL;
	setlocale(LC_NUMERIC, "C");

	// Hier is geen "'" prefix nodig omdat we de buffer direct naar FILE* schrijven en niet via _getTextValue() wrappen
	Mstring* _out = owned_string(__string(), owner);
	bool ok = false;

	if (_out != NULL) {
		if (jsonSerializeValue(&_out, val, owner)) {
			FILE* fp = fopen(path, "wb");
			if (fp != NULL) {
				const char* jsonChars = (const char*)string(_out);
				size_t len = _out->length;
				size_t written = fwrite(jsonChars, 1, len, fp);
				fclose(fp);
				ok = (written == len);
				if (!ok) {
					q2outputMessage(M_ERROR_PREFIX, "writeJSON() kon niet alle bytes naar '%s' schrijven.\n", path);
				}
			} else {
				q2outputMessage(M_ERROR_PREFIX, "writeJSON() kon bestand '%s' niet openen om te schrijven.\n", path);
			}
		} else {
			q2outputError("writeJSON() kon de waarde niet naar JSON serialiseren.");
		}
		FREE_STRING(_out, owner);
	}

	if (savedLocale != NULL) {
		setlocale(LC_NUMERIC, savedLocale);
		free(savedLocale);
	}
	return _getIntegerValue(ok ? 1 : 0);
}

// MDH@29DEC2026: combined with CURL functionality (replace by Mcurlai.h/c if you want to eventually)
// MDH@29DEC2026: M interface to the curl external library
#include <curl/curl.h>

typedef struct {
    char *data;
    size_t size;
} HttpBuffer;

static size_t http_write_callback(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t realsize = size * nmemb;
    HttpBuffer *mem = (HttpBuffer *)userp;
    char *ptr = realloc(mem->data, mem->size + realsize + 1);
    if (!ptr) return 0;
    mem->data = ptr;
    memcpy(&(mem->data[mem->size]), contents, realsize);
    mem->size += realsize;
    mem->data[mem->size] = '\0';
    return realsize;
}

// Hulpfunctie voor standaard HTTP-omschrijvingen (RFC 9110)
static const char* http_status_description(long code) {
    switch (code) {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 429: return "Too Many Requests";
        case 500: return "Internal Server Error";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        case 504: return "Gateway Timeout";
        default:  return (code >= 200 && code < 300) ? "OK" : "HTTP Error";
    }
}

static Mvalue* _getQuotedTextValue(const char* rawText,const char quoteChar) {DECLARE_OWNER(__LINE__);
    Mvalue* val = NULL;
    if (!rawText) rawText = "";
    Mstring *s = owned_string(__string(), owner);
    if (s) {
        if ((!quoteChar||string_append_char(s, quoteChar)) && (!rawText||string_append(s,rawText)))
        	  val = _getTextValue(string(s));
    	  FREE_STRING(s,owner);
    }
    return val;
}
/*
static Mvalue* _getQuotedTextValue(const char* rawText,const char quoteChar){DECLARE_OWNER(__LINE__);
    if (!rawText) rawText = "";
    Mstring *s = owned_string(__string(), owner);
    if (!s) return NULL;
    Mvalue* val=NULL;
    Mstring *p=NULL;
    p = string_append_char(s, quoteChar); // Voeg de vereiste quote-prefix toe
    p = string_append(p, rawText);
    if(p) val = _getTextValue(string(p));
    FREE_STRING((p?p:s),owner);
    return val;
}
*/

// Hulpfunctie (hoofdthread!): zet een Mmap om naar een curl_slist van "Key: Value" strings
static struct curl_slist* build_curl_headers_from_map(Mvalue* headersValue) {DECLARE_OWNER(__LINE__);
    if (!headersValue || headersValue->type == VT_UNDEFINED) return NULL;
    if (headersValue->type != VT_MAP || !headersValue->value._map) {
        q2outputError("HTTP headers must be provided as a map");
        return NULL;
    }

    struct curl_slist *list = NULL;
    Mmapelement *el = headersValue->value._map->_first;

    while (el) {
        if (el->_variable && el->_variable->_name && el->_variable->_value) {
            const char *key = el->_variable->_name->chars;
            // _getValueText(..., true, true) geeft de gedequote tekstrepresentatie van elke waarde (tekst of getal)
            Mstring *valStr = owned_string(_getValueText(el->_variable->_value, true, true), owner);
            if (valStr) {
                Mstring *headerLine = owned_string(__string(), owner);
                if (headerLine &&
                    string_append(headerLine, key) &&
                    string_append(headerLine, ": ") &&
                    string_append(headerLine, string(valStr))) {
                    list = curl_slist_append(list, string(headerLine));
                }
                if (headerLine) FREE_STRING(headerLine, owner);
                FREE_STRING(valStr, owner);
            }
        }
        el = el->_next;
    }
    return list;
}

#include <sys/time.h>
#include <errno.h>
// MDH@30DEC2026: generic http request data type
typedef struct AsyncHttpRequest {
    long long id;
    char *method;               // "GET", "POST", "PUT", "DELETE", etc.
    char *url;
    char *body;                 // Optionele request body (NULL bij GET)
    size_t body_len;
    struct curl_slist *headers; // Optionele HTTP headers
    bool done,cancelled;
    CURLcode res;
    long http_code;
    HttpBuffer chunk;
    struct AsyncHttpRequest *next;
} AsyncHttpRequest;

#include <pthread.h>
/*
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>
*/

static pthread_mutex_t http_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  http_cond  = PTHREAD_COND_INITIALIZER;
static AsyncHttpRequest *http_requests = NULL;
static long long next_http_id = 1;

// some cleanup stuff
// Progress callback: als libcurl ziet dat req->cancelled == true, breekt hij direct af (CURLE_ABORTED_BY_CALLBACK)
static int http_progress_callback(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
                                  curl_off_t ultotal, curl_off_t ulnow) {
    (void)dltotal; (void)dlnow; (void)ultotal; (void)ulnow;
    AsyncHttpRequest *req = (AsyncHttpRequest *)clientp;
    pthread_mutex_lock(&http_mutex);
    bool is_cancelled = req->cancelled;
    pthread_mutex_unlock(&http_mutex);
    return is_cancelled ? 1 : 0; // 1 = breek transfer direct af
}
/**
 * @brief requests \p URL and returns the response data (if any)
 * @details the map returned contains keys 'ok', 'status', 'error' and 'body'
 * @param URL path
 * @return NULL on failure, or a map containing the returned response on success
 */
Mvalue* Mhttpget(Mvalue* urlValue,Mvalue* headersValue){DECLARE_OWNER(__LINE__);
    /// (void)arg2; (void)arg3; (void)arg4; (void)arg5;

    if (NULL == urlValue || urlValue->type != VT_TEXT) {
        q2outputError("httpget expects a text URL as first argument");
        return NULL;
    }

    // Haal de C-string uit arg1 (pas aan naar jouw Mtext getter, bijv. string(arg1->value._text->text))
    /*
    Mstring* urlStr = owned_string(_getStringOfText(arg1->value._text, true), owner);
    if (!urlStr) return NULL;
    const char *url = string(urlStr);
    */
    const char* url=urlValue->value._text->_c; // easiest way ignoring the prefix

    // Maak de Mmap aan met VT_UNDEFINED zodat zowel integers als teksten erin passen
    /* replacing:
    Mvalue* mapVal = _getMapValue(VT_UNDEFINED, false, "Mhttpget");
    if (!mapVal) {
        FREE_STRING(urlStr, owner);
        return NULL;
    }
    */

    // setting up making the HTTP request
    CURL *curl = curl_easy_init();
    if (NULL == curl) {
        ////FREE_STRING(urlStr, owner);
        // Voeg evt. error toe aan mapVal of geef NULL terug
        q2outputError("Failed to initialize CURL");
        return NULL;
    }

    Mmap* _map=owned_map(__map("Mttpget"),owner);
    if(NULL == _map){
    	curl_easy_cleanup(curl);
    	q2outputError("Failed to create the HTTP query result map");
    	return NULL;
    }

    HttpBuffer chunk = { .data = malloc(1), .size = 0 };
    if (NULL == chunk.data) {
        curl_easy_cleanup(curl);
        FREE_MAP(_map,owner); ////FREE_STRING(urlStr, owner);
        q2outputError("Failed to initialize the HTTP buffer");
        return NULL;
    }
    chunk.data[0] = '\0';

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, http_write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&chunk);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "M-Interpreter/1.0");

    struct curl_slist *headers = headersValue ? build_curl_headers_from_map(headersValue) : NULL;
    if (headers) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    if (res == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);
    if (headers) curl_slist_free_all(headers); // prevents memory leak
    //////FREE_STRING(urlStr, owner);

    bool success = (res == CURLE_OK && http_code >= 200 && http_code < 300);
    const char* errText = "";
    if (res != CURLE_OK) {
        errText = curl_easy_strerror(res);
    } else if (!success) {
        errText = http_status_description(http_code);
    }

    // --- Vul de Mmap (gebruik hier jouw eigen Mvalue-constructors + vrijgave na assignValue) ---
    appendedToMap(_map, owner, "ok", _getIntegerValue(success ? M_TRUE : M_FALSE));
    appendedToMap(_map, owner, "status", _getIntegerValue(http_code));
    appendedToMap(_map, owner, "error", _getQuotedTextValue(errText,'\''));
    appendedToMap(_map, owner, "body", _getQuotedTextValue(chunk.data,'\''));
    //
    // (Vergeet hier evt. FREE_VALUE / unreference van vOk, vStatus, vError, vBody als assignValue count verhoogt!)

    free(chunk.data);
    return _getValueOfMap(disowned_map(_map,owner));
}

// MDH@29DEC2026: now the fun begins with asynchronous capabilities

// MDH@30DEC2026: improved http_worker_thread to handle generic http requests
// See AI output 30 december
static void free_async_request(AsyncHttpRequest *req) {
    if (!req) return;
    free(req->method);
    free(req->url);
    free(req->body);
    if (req->headers) curl_slist_free_all(req->headers);
    free(req->chunk.data);
    free(req);
}
static void finish_worker_with_error(AsyncHttpRequest *req, CURLcode errCode) {
    pthread_mutex_lock(&http_mutex);
    if (req->cancelled) {
        pthread_mutex_unlock(&http_mutex);
        free_async_request(req);
        return;
    }
    req->res = errCode;
    req->done = true;
    pthread_cond_broadcast(&http_cond);
    pthread_mutex_unlock(&http_mutex);
}
static void* http_worker_thread(void *arg) {
    AsyncHttpRequest *req = (AsyncHttpRequest *)arg;

    CURL *curl = curl_easy_init();
    if (!curl) { finish_worker_with_error(req, CURLE_FAILED_INIT); return NULL; }
    /* replacing (didn't take possible cancelling into account):
    if (!curl) {
        pthread_mutex_lock(&http_mutex);
        req->res = CURLE_FAILED_INIT;
        req->done = true;
        pthread_cond_broadcast(&http_cond);
        pthread_mutex_unlock(&http_mutex);
        return NULL;
    }
    */
    req->chunk.data = malloc(1);
    req->chunk.size = 0;
    if (!req->chunk.data) { curl_easy_cleanup(curl); finish_worker_with_error(req, CURLE_OUT_OF_MEMORY); return NULL; }
    /* replacing (did not take possible cancelling into account):
    if (!req->chunk.data) {
        curl_easy_cleanup(curl);
        pthread_mutex_lock(&http_mutex);
        req->res = CURLE_OUT_OF_MEMORY;
        req->done = true;
        pthread_cond_broadcast(&http_cond);
        pthread_mutex_unlock(&http_mutex);
        return NULL;
    }
    */
    req->chunk.data[0] = '\0';

    curl_easy_setopt(curl, CURLOPT_URL, req->url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, http_write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&req->chunk);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "M-Interpreter/1.0");
    // MDH@30DEC2026: additional options depending on specific method, whether the request as a body (like in a POST)
    //                and headers
    if (req->method && strcmp(req->method, "GET") != 0) {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, req->method);
    }
    if (req->body) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req->body);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)req->body_len);
    }
    if (req->headers) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, req->headers);
    }
    // additional options to be able to break of requests
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, http_progress_callback);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, (void *)req);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    }
    curl_easy_cleanup(curl);

    pthread_mutex_lock(&http_mutex);
    if (req->cancelled) {
        // De hoofdthread heeft dit verzoek al losgekoppeld en wil het niet meer hebben
        pthread_mutex_unlock(&http_mutex);
        free_async_request(req);
        return NULL;
    }
    req->res = res;
    req->http_code = http_code;
    req->done = true;
    pthread_cond_broadcast(&http_cond); // Wek de hoofdthread als die aan het wachten is
    pthread_mutex_unlock(&http_mutex);

    return NULL;
}
/* replacing the thread that only deals with a get request (see Mhttpget):
	typedef struct AsyncHttpRequest {
    long long id;
    char *url;
    bool done;
    bool consumed;
    CURLcode res;
    long http_code;
    HttpBuffer chunk;
    struct AsyncHttpRequest *next;
	} AsyncHttpRequest;
static void* http_worker_thread(void *arg) {
    AsyncHttpRequest *req = (AsyncHttpRequest *)arg;

    CURL *curl = curl_easy_init();
    if (!curl) {
        pthread_mutex_lock(&http_mutex);
        req->res = CURLE_FAILED_INIT;
        req->done = true;
        pthread_cond_broadcast(&http_cond);
        pthread_mutex_unlock(&http_mutex);
        return NULL;
    }

    req->chunk.data = malloc(1);
    req->chunk.size = 0;
    if (!req->chunk.data) {
        curl_easy_cleanup(curl);
        pthread_mutex_lock(&http_mutex);
        req->res = CURLE_OUT_OF_MEMORY;
        req->done = true;
        pthread_cond_broadcast(&http_cond);
        pthread_mutex_unlock(&http_mutex);
        return NULL;
    }
    req->chunk.data[0] = '\0';

    curl_easy_setopt(curl, CURLOPT_URL, req->url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, http_write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&req->chunk);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "M-Interpreter/1.0");

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    }
    curl_easy_cleanup(curl);

    pthread_mutex_lock(&http_mutex);
    req->res = res;
    req->http_code = http_code;
    req->done = true;
    pthread_cond_broadcast(&http_cond); // Wek de hoofdthread als die aan het wachten is
    pthread_mutex_unlock(&http_mutex);

    return NULL;
}
*/
// MDH@30DEC2026
static Mvalue* build_and_free_request_result(AsyncHttpRequest *req) {
    DECLARE_OWNER(__LINE__);
    if (!req) return NULL;

    Mmap* _map = owned_map(__map("MhttpAsync"), owner);
    if (!_map) {
        free_async_request(req);
        /* replacing:
        free(req->url);
        free(req->chunk.data);
        free(req);
        */
        return NULL;
    }

    bool success = (req->res == CURLE_OK && req->http_code >= 200 && req->http_code < 300);
    const char* errText = "";
    if (req->res != CURLE_OK) {
        errText = curl_easy_strerror(req->res);
    } else if (!success) {
        errText = http_status_description(req->http_code);
    }

    appendedToMap(_map, owner, "ok",     _getIntegerValue(success ? M_TRUE : M_FALSE));
    appendedToMap(_map, owner, "status", _getIntegerValue(req->http_code));
    appendedToMap(_map, owner, "error",  _getQuotedTextValue(errText, '"'));
    appendedToMap(_map, owner, "body",   _getQuotedTextValue(req->chunk.data ? req->chunk.data : "", '"'));

    free_async_request(req);
    /* replacing:
    free(req->url);
    free(req->chunk.data);
    free(req);
    */

    return _getValueOfMap(disowned_map(_map, owner));
}

// Zoekt een request op ID (aanroepen met http_mutex vergrendeld!)
static AsyncHttpRequest* find_request_locked(long long id) {
    AsyncHttpRequest *curr = http_requests;
    while (curr) {
        if (curr->id == id) return curr;
        curr = curr->next;
    }
    return NULL;
}

// Verwijdert een request uit de lijst (aanroepen met http_mutex vergrendeld!)
static void detach_request_locked(AsyncHttpRequest *target) {
    AsyncHttpRequest **curr = &http_requests;
    while (*curr) {
        if (*curr == target) {
            *curr = target->next;
            return;
        }
        curr = &((*curr)->next);
    }
}

Mvalue* Mhttpgetasync(Mvalue* urlValue, Mvalue* headersValue) {
    if (NULL == urlValue || urlValue->type != VT_TEXT) {
        q2outputError("httpGetAsync expects a text URL as first argument");
        return NULL;
    }
    if (headersValue && headersValue->type != VT_UNDEFINED && headersValue->type != VT_MAP) {
        q2outputError("httpGetAsync headers must be a map");
        return NULL;
    }

    AsyncHttpRequest *req = calloc(1, sizeof(AsyncHttpRequest));
    if (!req) return NULL;

    req->url = strdup(urlValue->value._text->_c);
    if (!req->url) {
        free(req);
        return NULL;
    }

    // 1. Zet de Mmap op de hoofdthread om naar een curl_slist
    if (headersValue && headersValue->type == VT_MAP) {
        req->headers = build_curl_headers_from_map(headersValue);
    }

    pthread_mutex_lock(&http_mutex);
    req->id = next_http_id++;
    req->next = http_requests;
    http_requests = req;
    long long id = req->id;
    pthread_mutex_unlock(&http_mutex);

    pthread_t tid;
    if (pthread_create(&tid, NULL, http_worker_thread, req) != 0) {
        pthread_mutex_lock(&http_mutex);
        detach_request_locked(req);
        pthread_mutex_unlock(&http_mutex);
        free_async_request(req); // 2. Ruimt nu ook req->headers netjes op!
        q2outputError("Failed to create HTTP worker thread");
        return NULL;
    }
    pthread_detach(tid);

    return _getIntegerValue(id);
}
/* replacing:
Mvalue* Mhttpgetasync(Mvalue* urlValue,Mvalue* headersValue) {
    if (NULL == urlValue || urlValue->type != VT_TEXT) {
        q2outputError("httpGetAsync expects a text URL as first argument");
        return NULL;
    }

    AsyncHttpRequest *req = calloc(1, sizeof(AsyncHttpRequest));
    if (!req) return NULL;

    req->url = strdup(urlValue->value._text->_c); // TODO or _strdup()?
    if (!req->url) {
        free(req);
        return NULL;
    }

    pthread_mutex_lock(&http_mutex);
    req->id = next_http_id++;
    req->next = http_requests;
    http_requests = req;
    long long id = req->id;
    pthread_mutex_unlock(&http_mutex);

    pthread_t tid;
    if (pthread_create(&tid, NULL, http_worker_thread, req) != 0) {
        pthread_mutex_lock(&http_mutex);
        detach_request_locked(req);
        pthread_mutex_unlock(&http_mutex);
        free(req->url);
        free(req);
        q2outputError("Failed to create HTTP worker thread");
        return NULL;
    }
    pthread_detach(tid); // Thread ruimt zichzelf op na voltooiing

    return _getIntegerValue(id);
}
*/
/* replaced below:
// Hulpfunctie om één specifieke handle af te wachten en op te halen
static Mvalue* wait_single_id(long long id) {
    pthread_mutex_lock(&http_mutex);
    AsyncHttpRequest *req = find_request_locked(id);
    if (!req) {
        pthread_mutex_unlock(&http_mutex);
        q2outputError("Unknown or already consumed HTTP handle");
        return NULL;
    }
    while (!req->done) {
        pthread_cond_wait(&http_cond, &http_mutex);
    }
    detach_request_locked(req);
    pthread_mutex_unlock(&http_mutex);

    return build_and_free_request_result(req);
}
*/
#include <sys/time.h>
// Mhttpwait and Mhttpwaitany helper functions for timeout functionality
static void calc_deadline(long long timeoutMs, struct timespec *ts) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    long long total_ns = (long long)tv.tv_usec * 1000LL + (timeoutMs % 1000LL) * 1000000LL;
    ts->tv_sec  = tv.tv_sec + (timeoutMs / 1000LL) + (total_ns / 1000000000LL);
    ts->tv_nsec = total_ns % 1000000000LL;
}

// Aangepaste wait_single_id met optionele timeoutMs (< 0 betekent onbeperkt wachten)
// NOTE assuming M_LL_INVALid to be negative (as it currently is)
static Mvalue* wait_single_id(long long id, long long timeoutMs) {
    struct timespec deadline;
    if (timeoutMs >= 0) calc_deadline(timeoutMs, &deadline);

    pthread_mutex_lock(&http_mutex);
    AsyncHttpRequest *req = find_request_locked(id);
    if (!req) {
        pthread_mutex_unlock(&http_mutex);
        q2outputError("Unknown or already consumed HTTP handle");
        return NULL;
    }

    int wait_res = 0;
    while (!req->done && wait_res != ETIMEDOUT) {
        if (timeoutMs >= 0) {
            wait_res = pthread_cond_timedwait(&http_cond, &http_mutex, &deadline);
        } else {
            pthread_cond_wait(&http_cond, &http_mutex);
        }
    }

    if (!req->done) {
        // Timeout verstreken! Laat req in de lijst staan zodat de gebruiker het later nog eens kan proberen
        pthread_mutex_unlock(&http_mutex);
        return NULL; // Of een Mmap met { ok: 0, status: 408, error: "Wait timeout", body: "" }
    }

    detach_request_locked(req);
    pthread_mutex_unlock(&http_mutex);
    return build_and_free_request_result(req);
}

Mvalue* Mhttpwait(Mvalue* handlesValue,Mvalue* timeoutMsValue) {
    DECLARE_OWNER(__LINE__);
    if (!handlesValue) {
        q2outputError("httpWait expects an integer handle or a list of handles");
        return NULL;
    }
    long long timeoutMs = getValueInteger(timeoutMsValue);
    if (handlesValue->type == VT_INTEGER)
        return wait_single_id(getValueInteger(handlesValue),timeoutMs);
    /* replacing:
    // TODO use getValueInteger() without checking the type here
    long long timeoutMs = (timeoutMsValue && timeoutMsValue->type == VT_INTEGER) ? getValueInteger(timeoutMsValue) : -1;
    // Geval 1: Enkele handle (VT_INTEGER)
    if (handlesValue->type == VT_INTEGER) {
        return wait_single_id(getValueInteger(handlesValue),timeoutMs);
    }
    */
    // Geval 2: Lijst van handles (VT_LIST)
    if (handlesValue->type == VT_LIST) {
        Mlist* inList = handlesValue->value._list;
        if (!inList) return NULL;

        // Valideer eerst dat alle elementen in de lijst VT_INTEGER zijn
        Mlistelement* el = inList->_first;
        while (el) {
            if (!el->_value || el->_value->type != VT_INTEGER) {
                q2outputError("httpWait list must contain only integer handles");
                return NULL;
            }
            el = el->_next;
        }

        Mlist* outList = owned_list(__list("Mhttpwait"), owner);
        if (!outList) {
            q2outputError("Failed to create result list in httpWait");
            return NULL;
        }
        outList->valuetype = VT_MAP;

        // Haal elk verzoek op (volgorde van invoerlijst blijft behouden)
        el = inList->_first;
        while (el) {
            long long id = getValueInteger(el->_value);
            Mvalue* resMapVal = wait_single_id(id,timeoutMs);
            // Ook als een handle ongeldig was (NULL), voegen we het resultaat toe zodat de indices blijven kloppen
            appendedToList(outList, owner, resMapVal, M_LL_INVALID);
            el = el->_next;
        }

        // Gebruik jouw lijst-wrapper functie (bijv. _getValueOfList, analoog aan _getValueOfMap)
        return _getValueOfList(DISOWNED_LIST(outList, owner));
    }

    q2outputError("httpWait expects an integer handle or a list of handles");
    return NULL;
}

Mvalue* Mhttpwaitany(Mvalue* arg1, Mvalue* arg2) {
    DECLARE_OWNER(__LINE__);
    if (!arg1 || arg1->type != VT_LIST || !arg1->value._list) {
        q2outputError("httpWaitAny expects a non-empty list of integer handles");
        return NULL;
    }

    // Lees optionele timeout in milliseconden (< 0 betekent onbeperkt wachten)
    long long timeoutMs = -1;
    if (arg2 && arg2->type != VT_UNDEFINED) {
        if (arg2->type != VT_INTEGER) {
            q2outputError("httpWaitAny timeout must be an integer (milliseconds)");
            return NULL;
        }
        timeoutMs = getValueInteger(arg2);
    }

    Mlist* inList = arg1->value._list;
    if (inList->numberOfElements == 0 || !inList->_first) {
        q2outputError("httpWaitAny requires at least one handle in the list");
        return NULL;
    }

    // Valideer types vooraf
    Mlistelement* el = inList->_first;
    while (el) {
        if (!el->_value || el->_value->type != VT_INTEGER) {
            q2outputError("httpWaitAny list must contain only integer handles");
            return NULL;
        }
        el = el->_next;
    }

    // Bereken de absolute deadline éénmalig vóór de lus
    struct timespec deadline;
    if (timeoutMs >= 0) {
        calc_deadline(timeoutMs, &deadline);
    }

    AsyncHttpRequest *readyReq = NULL;
    long long readyId = 0;
    int wait_res = 0;

    pthread_mutex_lock(&http_mutex);
    while (!readyReq) {
        bool anyValidPending = false;
        el = inList->_first;
        while (el) {
            long long id = getValueInteger(el->_value);
            AsyncHttpRequest *req = find_request_locked(id);
            if (req) {
                anyValidPending = true;
                if (req->done) {
                    readyReq = req;
                    readyId = id;
                    break;
                }
            }
            el = el->_next;
        }

        if (readyReq) {
            detach_request_locked(readyReq);
            break;
        }

        if (!anyValidPending) {
            pthread_mutex_unlock(&http_mutex);
            q2outputError("None of the handles in httpWaitAny are active");
            return NULL;
        }

        // Stop met wachten als de deadline verstreken is
        if (wait_res == ETIMEDOUT) {
            pthread_mutex_unlock(&http_mutex);
            return NULL; // Of een lege Mmap / { handle: 0, timedOut: 1 } als je liever geen NULL teruggeeft
        }

        if (timeoutMs >= 0) {
            wait_res = pthread_cond_timedwait(&http_cond, &http_mutex, &deadline);
        } else {
            pthread_cond_wait(&http_cond, &http_mutex);
        }
    }
    pthread_mutex_unlock(&http_mutex);

    // Bouw op de hoofdthread het resultaat op voor de handle die klaar was
    Mvalue* responseMapVal = build_and_free_request_result(readyReq);
    if (!responseMapVal) return NULL;

    Mmap* wrapperMap = owned_map(__map("Mhttpwaitany"), owner);
    if (!wrapperMap) return NULL;

    appendedToMap(wrapperMap, owner, "handle",   _getIntegerValue(readyId));
    appendedToMap(wrapperMap, owner, "response", responseMapVal);

    return _getValueOfMap(disowned_map(wrapperMap, owner));
}
/* replacing:
Mvalue* Mhttpwaitany(Mvalue* handlesValue,Mvalue* timeoutMsValue) {
    DECLARE_OWNER(__LINE__);
    if (!handlesValue || handlesValue->type != VT_LIST || !handlesValue->value._list) {
        q2outputError("httpWaitAny expects a non-empty list of integer handles");
        return NULL;
    }

    Mlist* inList = handlesValue->value._list;
    if (inList->numberOfElements == 0 || !inList->_first) {
        q2outputError("httpWaitAny requires at least one handle in the list");
        return NULL;
    }
    // TODO use getValueInteger() without checking the type here
    long long timeoutMs = (timeoutMsValue && timeoutMsValue->type == VT_INTEGER) ? getValueInteger(timeoutMsValue) : -1;

    // Valideer types vooraf
    Mlistelement* el = inList->_first;
    while (el) {
        if (!el->_value || el->_value->type != VT_INTEGER) {
            q2outputError("httpWaitAny list must contain only integer handles");
            return NULL;
        }
        el = el->_next;
    }

    AsyncHttpRequest *readyReq = NULL;
    long long readyId = 0;

    pthread_mutex_lock(&http_mutex);
    while (!readyReq) {
        bool anyValidPending = false;
        el = inList->_first;
        while (el) {
            long long id = getValueInteger(el->_value);
            AsyncHttpRequest *req = find_request_locked(id);
            if (req) {
                anyValidPending = true;
                if (req->done) {
                    readyReq = req;
                    readyId = id;
                    break;
                }
            }
            el = el->_next;
        }

        if (readyReq) {
            detach_request_locked(readyReq);
            break;
        }

        if (!anyValidPending) {
            pthread_mutex_unlock(&http_mutex);
            q2outputError("None of the handles in httpWaitAny are active");
            return NULL;
        }

        // Slaap tot één van de worker-threads pthread_cond_broadcast(&http_cond) aanroept
        pthread_cond_wait(&http_cond, &http_mutex);
    }
    pthread_mutex_unlock(&http_mutex);

    // Bouw op de hoofdthread het resultaat op
    Mvalue* responseMapVal = build_and_free_request_result(readyReq);
    if (!responseMapVal) return NULL;

    Mmap* wrapperMap = owned_map(__map("Mhttpwaitany"), owner);
    if (!wrapperMap) return NULL;

    appendedToMap(wrapperMap, owner, "handle",   _getIntegerValue(readyId));
    appendedToMap(wrapperMap, owner, "response", responseMapVal);

    return _getValueOfMap(disowned_map(wrapperMap, owner));
}
*/
/* example M code:
	r1 = httpGetAsync("https://jsonplaceholder.typicode.com/todos/1")
	r2 = httpGetAsync("https://jsonplaceholder.typicode.com/todos/2")

	// one by one or get all at once
	res1 = httpWait(r1)
	all = httpWait([r1, r2])      // wait until both are done
	first = httpWaitAny([r1, r2]) // wait until the fastest is done
 */

// MDH@30DEC2026: there are always better ways to do things like generic http requests like curl does

static long long start_http_request(const char *method, Mvalue* urlVal, Mvalue* bodyVal, Mvalue* headersVal) {
    if (!urlVal || urlVal->type != VT_TEXT) {
        q2outputError("HTTP request expects a text URL");
        return 0;
    }
    if (bodyVal && bodyVal->type != VT_UNDEFINED && bodyVal->type != VT_TEXT) {
        q2outputError("HTTP request body must be text");
        return 0;
    }
    if (headersVal && headersVal->type != VT_UNDEFINED && headersVal->type != VT_MAP) {
        q2outputError("HTTP request headers must be a map");
        return 0;
    }

    AsyncHttpRequest *req = calloc(1, sizeof(AsyncHttpRequest));
    if (!req) return 0;

    req->method = strdup(method ? method : "GET");
    req->url    = strdup(urlVal->value._text->_c);
    if (bodyVal && bodyVal->type == VT_TEXT) {
        req->body = strdup(bodyVal->value._text->_c);
        req->body_len = strlen(req->body);
    }
    req->headers = build_curl_headers_from_map(headersVal);

    if (!req->method || !req->url) {
        free_async_request(req);
        return 0;
    }

    pthread_mutex_lock(&http_mutex);
    req->id = next_http_id++;
    req->next = http_requests;
    http_requests = req;
    long long id = req->id;
    pthread_mutex_unlock(&http_mutex);

    pthread_t tid;
    if (pthread_create(&tid, NULL, http_worker_thread, req) != 0) {
        pthread_mutex_lock(&http_mutex);
        detach_request_locked(req);
        pthread_mutex_unlock(&http_mutex);
        free_async_request(req);
        q2outputError("Failed to create HTTP worker thread");
        return 0;
    }
    pthread_detach(tid);
    return id;
}

// MDH@30DEC2026: global built-in functions
// Voorbeeld: httpPost & httpPostAsync
Mvalue* Mhttppostasync(Mvalue* url, Mvalue* body, Mvalue* headers) {
    long long id = start_http_request("POST", url, body, headers);
    return (id > 0 ? _getIntegerValue(id) : NULL);
}

Mvalue* Mhttppost(Mvalue* url, Mvalue* body, Mvalue* headers) {
    long long id = start_http_request("POST", url, body, headers);
    return (id > 0 ? wait_single_id(id, -1) : NULL); // -1 = geen extra wacht-timeout (libcurl heeft al 15s)
}

// Generiek: httpRequest("PUT", url, body, headers)
Mvalue* Mhttprequestasync(Mvalue* method, Mvalue* url, Mvalue* body, Mvalue* headers) {
    if (!method || method->type != VT_TEXT) {
        q2outputError("httpRequestAsync expects a text HTTP method as first argument");
        return NULL;
    }
    long long id = start_http_request(method->value._text->_c, url, body, headers);
    return (id > 0 ? _getIntegerValue(id) : NULL);
}

Mvalue* Mhttprequest(Mvalue* method, Mvalue* url, Mvalue* body, Mvalue* headers) {
    if (!method || method->type != VT_TEXT) {
        q2outputError("httpRequest expects a text HTTP method as first argument");
        return NULL;
    }
    long long id = start_http_request(method->value._text->_c, url, body, headers);
    return (id > 0 ? wait_single_id(id, -1) : NULL);
}

static bool cancel_single_id(long long id) {
    pthread_mutex_lock(&http_mutex);
    AsyncHttpRequest *req = find_request_locked(id);
    if (!req) {
        pthread_mutex_unlock(&http_mutex);
        return false; // Bestond niet of was al opgehaald
    }

    // Haal hem direct uit de actieve lijst zodat niemand er meer op kan wachten
    detach_request_locked(req);

    if (req->done) {
        // Worker-thread is al helemaal klaar: hoofdthread ruimt hem direct op
        pthread_mutex_unlock(&http_mutex);
        free_async_request(req);
    } else {
        // Worker-thread loopt nog: markeer als cancelled zodat de worker zichzelf opruimt
        req->cancelled = true;
        pthread_mutex_unlock(&http_mutex);
    }
    return true;
}

Mvalue* Mhttpcancel(Mvalue* arg1) {
    if (!arg1) {
        q2outputError("httpCancel expects an integer handle or a list of handles");
        return NULL;
    }

    if (arg1->type == VT_INTEGER) {
        bool ok = cancel_single_id(getValueInteger(arg1));
        return _getIntegerValue(ok ? 1 : 0);
    }

    if (arg1->type == VT_LIST && arg1->value._list) {
        long long cancelledCount = 0;
        Mlistelement *el = arg1->value._list->_first;
        while (el) {
            if (el->_value && el->_value->type == VT_INTEGER) {
                if (cancel_single_id(getValueInteger(el->_value))) {
                    cancelledCount++;
                }
            }
            el = el->_next;
        }
        return _getIntegerValue(cancelledCount);
    }

    q2outputError("httpCancel expects an integer handle or a list of handles");
    return NULL;
}

/**
 // some example M code:
 h1 = httpGetAsync("https://server1.example.com/data")
 h2 = httpGetAsync("https://server2.example.com/data")

 snelste = httpWaitAny([h1, h2], 3000)
 if (snelste != undefined) {
     print("Winnaar: " + snelste.handle)
     // Breek beide overige handles veilig af (de al opgehaalde winnaar wordt genegeerd)
     httpCancel([h1, h2])
 } else {
     print("Beide servers te traag, alles afgebroken")
     httpCancel([h1, h2])
 }

 */
