#include "Mcsvai.h"
#include <ctype.h>
#include <locale.h>
#include <stdbool.h>

extern unsigned long long M_MODULE_DEBUGGING;
extern const char * const M_ERROR_PREFIX;
extern const long long M_TRUE;
extern const long long M_FALSE;
extern const long long M_LL_INVALID;

#ifndef __PRODUCTION__
static Mallocationowner getOwner(uint16_t id){return (Mallocationowner){MI_CSVAI,id};}
#endif

typedef struct {
	char** cells;
	size_t count;
	size_t capacity;
} CsvRow;

typedef struct {
	CsvRow* rows;
	size_t count;
	size_t capacity;
	size_t maxCols;
} CsvGrid;

static void csvGridInit(CsvGrid* g) {
	g->rows = NULL;
	g->count = 0;
	g->capacity = 0;
	g->maxCols = 0;
}

static void csvGridFree(CsvGrid* g) {
	if (g == NULL) return;
	for (size_t r = 0; r < g->count; r++) {
		for (size_t c = 0; c < g->rows[r].count; c++) {
			free(g->rows[r].cells[c]);
		}
		free(g->rows[r].cells);
	}
	free(g->rows);
	g->rows = NULL;
	g->count = 0;
	g->capacity = 0;
}

static CsvRow* csvGridAddRow(CsvGrid* g) {
	if (g->count >= g->capacity) {
		size_t newCap = (g->capacity == 0) ? 16 : g->capacity * 2;
		CsvRow* nr = (CsvRow*)realloc(g->rows, newCap * sizeof(CsvRow));
		if (nr == NULL) return NULL;
		g->rows = nr;
		g->capacity = newCap;
	}
	CsvRow* row = &g->rows[g->count++];
	row->cells = NULL;
	row->count = 0;
	row->capacity = 0;
	return row;
}

static bool csvRowAddCell(CsvGrid* g, CsvRow* row, char* ownedCellStr) {
	if (row->count >= row->capacity) {
		size_t newCap = (row->capacity == 0) ? 8 : row->capacity * 2;
		char** nc = (char**)realloc(row->cells, newCap * sizeof(char*));
		if (nc == NULL) {
			free(ownedCellStr);
			return false;
		}
		row->cells = nc;
		row->capacity = newCap;
	}
	row->cells[row->count++] = ownedCellStr;
	if (row->count > g->maxCols) g->maxCols = row->count;
	return true;
}

static char csvDetectDelimiter(const char* src, size_t len) {
	size_t commas = 0, semis = 0, tabs = 0;
	bool inQuotes = false;
	for (size_t i = 0; i < len; i++) {
		char c = src[i];
		if (c == '"') {
			inQuotes = !inQuotes;
		} else if (!inQuotes) {
			if (c == '\n' || c == '\r') break;
			if (c == ',') commas++;
			else if (c == ';') semis++;
			else if (c == '\t') tabs++;
		}
	}
	if (semis > commas && semis >= tabs) return ';';
	if (tabs > commas && tabs > semis) return '\t';
	return ',';
}

static bool csvParseToGrid(const char* src, size_t len, char delimiter, CsvGrid* grid) {
	csvGridInit(grid);
	if (len == 0) return true;

	size_t pos = 0;
	CsvRow* curRow = csvGridAddRow(grid);
	if (curRow == NULL) return false;

	while (pos <= len) {
		size_t cap = 64, cellLen = 0;
		char* cell = (char*)malloc(cap);
		if (cell == NULL) {
			csvGridFree(grid);
			return false;
		}

		if (pos < len && src[pos] == '"') {
			// Quoted field (RFC-4180)
			pos++;
			while (pos < len) {
				char c = src[pos++];
				if (c == '"') {
					if (pos < len && src[pos] == '"') {
						// Geescapete dubbele quote ""
						if (cellLen + 2 >= cap) { cap *= 2; cell = (char*)realloc(cell, cap); }
						cell[cellLen++] = '"';
						pos++;
					} else {
						break; // Einde van quoted field
					}
				} else {
					if (cellLen + 2 >= cap) { cap *= 2; cell = (char*)realloc(cell, cap); }
					cell[cellLen++] = c;
				}
			}
			// Sla eventuele spaties na sluitquote tot delimiter/newline over
			while (pos < len && src[pos] != delimiter && src[pos] != '\n' && src[pos] != '\r') {
				pos++;
			}
		} else {
			// Unquoted field
			while (pos < len && src[pos] != delimiter && src[pos] != '\n' && src[pos] != '\r') {
				if (cellLen + 2 >= cap) { cap *= 2; cell = (char*)realloc(cell, cap); }
				cell[cellLen++] = src[pos++];
			}
		}
		cell[cellLen] = '\0';

		if (!csvRowAddCell(grid, curRow, cell)) {
			csvGridFree(grid);
			return false;
		}

		if (pos >= len) break;

		if (src[pos] == delimiter) {
			pos++;
			// Als bestand eindigt op een delimiter, voeg nog een lege cel toe
			if (pos == len) {
				char* emptyCell = strdup("");
				if (!csvRowAddCell(grid, curRow, emptyCell)) {
					csvGridFree(grid);
					return false;
				}
				break;
			}
		} else if (src[pos] == '\r' || src[pos] == '\n') {
			if (src[pos] == '\r' && pos + 1 < len && src[pos + 1] == '\n') pos += 2;
			else pos++;
			if (pos >= len) break; // Negeer trailing newline aan het einde van het bestand
			curRow = csvGridAddRow(grid);
			if (curRow == NULL) {
				csvGridFree(grid);
				return false;
			}
		}
	}
	return true;
}

typedef enum {
	COL_EMPTY = 0,
	COL_BOOL,
	COL_INT,
	COL_DECIMAL,
	COL_TEXT
} CsvColKind;

static bool isEmptyOrNA(const char* s) {
	if (s == NULL) return true;
	while (*s == ' ' || *s == '\t') s++;
	if (*s == '\0') return true;
	if (strcasecmp(s, "null") == 0 || strcasecmp(s, "na") == 0 || strcasecmp(s, "nan") == 0) return true;
	return false;
}

static CsvColKind classifyToken(const char* raw, char decimalSep) {
	while (*raw == ' ' || *raw == '\t') raw++;
	size_t len = strlen(raw);
	while (len > 0 && (raw[len - 1] == ' ' || raw[len - 1] == '\t')) len--;
	if (len == 0) return COL_EMPTY;

	if ((len == 4 && strncasecmp(raw, "true", 4) == 0) ||
	    (len == 5 && strncasecmp(raw, "false", 5) == 0)) {
		return COL_BOOL;
	}

	size_t i = 0;
	if (raw[i] == '+' || raw[i] == '-') i++;
	if (i >= len) return COL_TEXT;

	bool hasDigits = false;
	bool hasDecimalOrExp = false;

	while (i < len && isdigit((unsigned char)raw[i])) {
		hasDigits = true;
		i++;
	}
	if (i < len && raw[i] == decimalSep) {
		hasDecimalOrExp = true;
		i++;
		while (i < len && isdigit((unsigned char)raw[i])) {
			hasDigits = true;
			i++;
		}
	}
	if (!hasDigits) return COL_TEXT;

	if (i < len && (raw[i] == 'e' || raw[i] == 'E')) {
		hasDecimalOrExp = true;
		i++;
		if (i < len && (raw[i] == '+' || raw[i] == '-')) i++;
		if (i >= len || !isdigit((unsigned char)raw[i])) return COL_TEXT;
		while (i < len && isdigit((unsigned char)raw[i])) i++;
	}

	if (i != len) return COL_TEXT;
	return hasDecimalOrExp ? COL_DECIMAL : COL_INT;
}

static Mvalue* parseCsvCellValue(const char* raw, CsvColKind colKind, char decimalSep, Mallocationowner owner) {
	if (isEmptyOrNA(raw)) {
		return _getUndefinedValue();
	}

	// Trim voor numerieke/boolean conversie
	const char* start = raw;
	while (*start == ' ' || *start == '\t') start++;
	size_t len = strlen(start);
	while (len > 0 && (start[len - 1] == ' ' || start[len - 1] == '\t')) len--;

	if (colKind == COL_BOOL) {
		return _getIntegerValue(strncasecmp(start, "true", 4) == 0 ? 1 : 0);
	}

	if (colKind == COL_INT) {
		char* buf = (char*)malloc(len + 1);
		if (buf == NULL) return _getUndefinedValue();
		memcpy(buf, start, len);
		buf[len] = '\0';
		if (buf[0] == '+') memmove(buf, buf + 1, len); // mp_read_radix verwacht geen '+' prefix

		Mvalue* res = NULL;
		Mbiginteger* _bi = owned_biginteger(__biginteger(), owner);
		if (_bi != NULL && mp_read_radix(MP_INT_POINTER(_bi), buf, 10) == MP_OKAY) {
			if (mp_cmp(MP_INT_POINTER(_bi), MP_INT_POINTER(getBigintegerLLMin())) != MP_LT &&
			    mp_cmp(MP_INT_POINTER(_bi), MP_INT_POINTER(getBigintegerLLMax())) != MP_GT) {
				long long ll = mp_get_i64(MP_INT_POINTER(_bi));
				FREE_BIGINTEGER(_bi, owner);
				res = _getIntegerValue(ll);
			} else {
				res = _getValueOfBiginteger(disowned_biginteger(_bi, owner));
			}
		} else {
			if (_bi != NULL) FREE_BIGINTEGER(_bi, owner);
			res = _getUndefinedValue();
		}
		free(buf);
		return res;
	}

	if (colKind == COL_DECIMAL) {
		char* buf = (char*)malloc(len + 1);
		if (buf == NULL) return _getUndefinedValue();
		for (size_t i = 0; i < len; i++) {
			buf[i] = (start[i] == decimalSep) ? '.' : start[i];
		}
		buf[len] = '\0';

		Mvalue* res = NULL;
		Mdecimal* _dec = _getTextDecimal(buf, 0, NULL);
		if (_dec != NULL && !mpd_isnan(_dec->mpd)) {
			res = _getValueOfDecimal(_dec);
		} else {
			if (_dec != NULL) free_decimal(_dec);
			res = _getUndefinedValue();
		}
		free(buf);
		return res;
	}

	// COL_TEXT: behoud exacte string met '\'' prefix voor Mtext.presuffix
	Mstring* _s = owned_string(_getString("'"), owner);
	if (_s == NULL) return NULL;
	_s = string_append(_s, raw);
	Mvalue* tv = _getTextValue((char*)string(_s));
	FREE_STRING(_s, owner);
	return tv;
}

// Helper: lees een optionele tekst-property uit een Mmap
const char* getMapStringOption(Mmap* map, const char* key, const char* fallback, Mstring** outOwned, Mallocationowner owner) {
	if (map == NULL) return fallback;
	Mvalue* v = getValueOfAttribute(map, (char*)key);
	if (v == NULL) return fallback;
	Mstring* _txt = owned_string(_getValueText(v, true, false), owner);
	if (_txt != NULL) {
		if (*outOwned != NULL) FREE_STRING(*outOwned, owner);
		*outOwned = _txt;
		return string(_txt);
	}
	return fallback;
}
// Helper: converteer elk M numeriek type naar een C double (retourneert false bij NaN/niet-numeriek)
bool mValueToDouble(Mvalue* val, double* out) {DECLARE_OWNER(__LINE__);
	if (val == NULL || out == NULL) return false;
	if (val->type == VT_FLOAT && val->value._float != NULL) {
		*out = (double)(val->value._float->ld);
		return !isnan(*out) && !isinf(*out);
	}
	if (val->type == VT_INTEGER && val->value._integer != NULL) {
		long long ll=val->value._integer->ll;
		if(ll==M_LL_INVALID)return false;
		*out = (double)(ll);
		return true;
	}
	// Fallback voor VT_DECIMAL, VT_RATIONAL, VT_BIGINTEGER via _getValueText
	Mstring* _txt = owned_string(_getValueText(val, true, false), owner);
	if (_txt != NULL) {
		///////printf("  '%s'%s",string(_txt),VALUETYPENAMES[val->type]);
		char* endptr = NULL;
		const char* s = string(_txt);
		double d = strtod(s, &endptr); // MDH@20DEC2026: TODO is locale sensitive!!!! so we might use another function to do this (perhaps Md??)
		bool ok = (endptr != s && !isnan(d) && !isinf(d));
		FREE_STRING(_txt, owner);
		if (ok) {
			printf("%f",d);
			*out = d;
			return true;
		}
	}
	return false;
}
// Helper: lees een optionele boolean/integer property uit een Mmap (bijv. true/false of 1/0)
bool getMapBoolOption(Mmap* map, const char* key, bool fallback) {DECLARE_OWNER(__LINE__);
	if (map == NULL) return fallback;
	Mvalue* v = getValueOfAttribute(map, (char*)key);
	if (v == NULL) return fallback;
	double d;
	if (mValueToDouble(v, &d)) return (d != 0.0);
	Mstring* _txt = owned_string(_getValueText(v, false, false), owner);
	if (_txt != NULL) {
		const char* s = string(_txt);
		bool res = (strcasecmp(s, "true") == 0 || strcmp(s, "1") == 0 || strcasecmp(s, "yes") == 0);
		FREE_STRING(_txt, owner);
		return res;
	}
	return fallback;
}

static Mvalue* buildCsvResultFromText(const char* raw, size_t len, Mmap* opts, Mallocationowner owner) {
	// Sla eventuele UTF-8 BOM over
	if (len >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
		raw += 3;
		len -= 3;
	}

	Mstring *_sDelim = NULL, *_sDec = NULL;
	const char* delimOpt = getMapStringOption(opts, "delimiter", "", &_sDelim, owner);
	char delimiter = (delimOpt != NULL && delimOpt[0] != '\0') ? delimOpt[0] : csvDetectDelimiter(raw, len);

	const char* decOpt = getMapStringOption(opts, "decimal", "", &_sDec, owner);
	char decimalSep = (decOpt != NULL && decOpt[0] != '\0') ? decOpt[0] : (delimiter == ';' ? ',' : '.');

	bool hasHeader  = getMapBoolOption(opts, "header", true);
	bool inferTypes = getMapBoolOption(opts, "inferTypes", true);

	if (_sDelim) FREE_STRING(_sDelim, owner);
	if (_sDec)   FREE_STRING(_sDec, owner);

	char* oldLocale = setlocale(LC_NUMERIC, NULL);
	char* savedLocale = oldLocale ? strdup(oldLocale) : NULL;
	setlocale(LC_NUMERIC, "C");

	CsvGrid grid;
	if (!csvParseToGrid(raw, len, delimiter, &grid)) {
		if (savedLocale) { setlocale(LC_NUMERIC, savedLocale); free(savedLocale); }
		q2outputError("Fout bij parsen van CSV-data.");
		return NULL;
	}

	size_t startRow = (hasHeader && grid.count > 0) ? 1 : 0;
	size_t numCols = grid.maxCols;

	Mmap* _resMap = hasHeader ? owned_map(__map("fromCSV"), owner) : NULL;
	_resMap->valuetype=VT_LIST; // MDH@25DEC2026: this is more generic (and has the same effect of being shown as a table)
	// replacing:
	_resMap->is_csv=true; // MDH@25DEC2026: by marking it as CSV table it will be recognized as such in Jupyter sessions

	Mlist* _resList = !hasHeader ? owned_list(__list("fromCSV"), owner) : NULL;

	for (size_t c = 0; c < numCols; c++) {
		// Bepaal gedeeld kolomtype
		CsvColKind colKind = inferTypes ? COL_EMPTY : COL_TEXT;
		if (inferTypes) {
			for (size_t r = startRow; r < grid.count; r++) {
				const char* cell = (c < grid.rows[r].count) ? grid.rows[r].cells[c] : "";
				if (isEmptyOrNA(cell)) continue;
				CsvColKind k = classifyToken(cell, decimalSep);
				if (colKind == COL_EMPTY) {
					colKind = k;
				} else if (colKind != k) {
					if ((colKind == COL_INT && k == COL_DECIMAL) || (colKind == COL_DECIMAL && k == COL_INT)) {
						colKind = COL_DECIMAL;
					} else {
						colKind = COL_TEXT;
						break;
					}
				}
			}
			if (colKind == COL_EMPTY) colKind = COL_TEXT;
		}

		Mlist* _colList = owned_list(__list("fromCSV_col"), owner);
		if (_colList == NULL) continue;

		for (size_t r = startRow; r < grid.count; r++) {
			const char* cell = (c < grid.rows[r].count) ? grid.rows[r].cells[c] : "";
			Mvalue* val = parseCsvCellValue(cell, colKind, decimalSep, owner);
			appendedToList(_colList, owner, val, M_LL_INVALID);
		}

		Mvalue* colVal = _getValueOfList(disowned_list(_colList, owner));
		if (hasHeader) {
			char defaultName[32];
			const char* colName = NULL;
			if (grid.count > 0 && c < grid.rows[0].count && grid.rows[0].cells[c][0] != '\0') {
				colName = grid.rows[0].cells[c];
			} else {
				snprintf(defaultName, sizeof(defaultName), "col%zu", c + 1);
				colName = defaultName;
			}
			appendedToMap(_resMap, owner, (char*)colName, colVal);
		} else {
			appendedToList(_resList, owner, colVal, M_LL_INVALID);
		}
	}

	csvGridFree(&grid);
	if (savedLocale) { setlocale(LC_NUMERIC, savedLocale); free(savedLocale); }

	return hasHeader
		? _getValueOfMap(disowned_map(_resMap, owner))
		: _getValueOfList(disowned_list(_resList, owner));
}

/**
 * @brief M builtin: fromCSV(csvText, opts?) -> Mmap* of Mlist*
 */
Mvalue* MfromCSV(Mvalue* csvTextValue, Mvalue* optsValue) {
	DECLARE_OWNER(__LINE__);
	if (csvTextValue == NULL || csvTextValue->type != VT_TEXT || csvTextValue->value._text == NULL) {
		q2outputError("fromCSV() verwacht een tekstwaarde als eerste argument.");
		return NULL;
	}
	Mmap* opts = (optsValue != NULL && optsValue->type == VT_MAP) ? optsValue->value._map : NULL;
	const char* raw = (const char*)csvTextValue->value._text->_c;
	return buildCsvResultFromText(raw, strlen(raw), opts, owner);
}

/**
 * @brief M builtin: readCSV(filePath, opts?) -> Mmap* of Mlist*
 */
Mvalue* MreadCSV(Mvalue* filePathValue, Mvalue* optsValue) {
	DECLARE_OWNER(__LINE__);
	if (filePathValue == NULL || filePathValue->type != VT_TEXT || filePathValue->value._text == NULL) {
		q2outputError("readCSV() verwacht een bestandspad als eerste argument.");
		return NULL;
	}
	Mmap* opts = (optsValue != NULL && optsValue->type == VT_MAP) ? optsValue->value._map : NULL;
	const char* path = (const char*)filePathValue->value._text->_c;

	FILE* fp = fopen(path, "rb");
	if (fp == NULL) {
		q2outputMessage(M_ERROR_PREFIX, "readCSV() kon bestand '%s' niet openen.\n", path);
		return NULL;
	}
	fseek(fp, 0, SEEK_END);
	long fileSize = ftell(fp);
	if (fileSize < 0) { fclose(fp); return NULL; }
	rewind(fp);

	char* buf = (char*)malloc((size_t)fileSize + 1);
	if (buf == NULL) { fclose(fp); return NULL; }
	size_t bytesRead = fread(buf, 1, (size_t)fileSize, fp);
	fclose(fp);
	buf[bytesRead] = '\0';

	Mvalue* res = buildCsvResultFromText(buf, bytesRead, opts, owner);
	free(buf);
	return res;
}

static void csvAppendField(Mstring** outPtr, const char* raw, char delimiter, bool forceQuote) {
	if (raw == NULL) return;
	bool needsQuote = forceQuote;
	if (!needsQuote) {
		for (const char* p = raw; *p != '\0'; p++) {
			if (*p == delimiter || *p == '"' || *p == '\n' || *p == '\r') {
				needsQuote = true;
				break;
			}
		}
	}
	if (!needsQuote) {
		*outPtr = string_append(*outPtr, raw);
		return;
	}
	*outPtr = string_append_char(*outPtr, '"');
	for (const char* p = raw; *p != '\0'; p++) {
		if (*p == '"') {
			*outPtr = string_append(*outPtr, "\"\"");
		} else {
			*outPtr = string_append_char(*outPtr, *p);
		}
	}
	*outPtr = string_append_char(*outPtr, '"');
}

static void csvAppendCellValue(Mstring** outPtr, Mvalue* val, char delimiter, char decimalSep, Mallocationowner owner) {
	if (val == NULL || val->type == VT_UNDEFINED) {
		return; // Lege cel voor null / undefined
	}

	switch (val->type) {
		case VT_INTEGER: {
			if (val->value._integer == NULL || val->value._integer->ll == LLONG_MIN) {
				return; // NAI -> lege cel
			}
			char buf[32];
			snprintf(buf, sizeof(buf), "%lld", val->value._integer->ll);
			*outPtr = string_append(*outPtr, buf);
			break;
		}
		case VT_BIGINTEGER: {
			if (val->value._biginteger == NULL) return;
			int radixSize = 0;
			if (mp_radix_size(MP_INT_POINTER(val->value._biginteger), 10, &radixSize) == MP_OKAY && radixSize > 0) {
				char* buf = (char*)malloc((size_t)radixSize);
				if (buf != NULL) {
					mp_to_radix(MP_INT_POINTER(val->value._biginteger), buf, (size_t)radixSize, NULL, 10);
					*outPtr = string_append(*outPtr, buf);
					free(buf);
				}
			}
			break;
		}
		case VT_DECIMAL: {
			if (val->value._decimal == NULL) return;
			Mstring* _dt = owned_string(_getDecimalText(val->value._decimal, false), owner);
			if (_dt != NULL) {
				char* s = (char*)string(_dt);
				if (decimalSep != '.' && s != NULL) {
					for (char* p = s; *p != '\0'; p++) {
						if (*p == '.') *p = decimalSep;
					}
				}
				csvAppendField(outPtr, s, delimiter, false);
				FREE_STRING(_dt, owner);
			}
			break;
		}
		case VT_RATIONAL: {
			if (val->value._rational == NULL) return;
			Mdecimal* _dec = _getRationalDecimal(val->value._rational, NULL);
			if (_dec != NULL) {
				Mstring* _dt = owned_string(_getDecimalText(_dec, false), owner);
				free_decimal(_dec);
				if (_dt != NULL) {
					char* s = (char*)string(_dt);
					if (decimalSep != '.' && s != NULL) {
						for (char* p = s; *p != '\0'; p++) {
							if (*p == '.') *p = decimalSep;
						}
					}
					csvAppendField(outPtr, s, delimiter, false);
					FREE_STRING(_dt, owner);
				}
			}
			break;
		}
		case VT_FLOAT: {
			if (val->value._float == NULL || isnan(val->value._float->ld) || isinf(val->value._float->ld)) {
				return;
			}
			char buf[64];
			snprintf(buf, sizeof(buf), "%.17Lg", val->value._float->ld);
			if (decimalSep != '.') {
				for (char* p = buf; *p != '\0'; p++) {
					if (*p == '.') *p = decimalSep;
				}
			}
			csvAppendField(outPtr, buf, delimiter, false);
			break;
		}
		case VT_TEXT: {
			const char* txt = (val->value._text != NULL) ? (const char*)val->value._text->_c : "";
			csvAppendField(outPtr, txt, delimiter, false);
			break;
		}
		default:
			break;
	}
}

static size_t csvGetSeqLength(Mvalue* col) {
	if (col == NULL) return 0;
	if (col->type == VT_ARRAY && col->value._array != NULL && col->value._array->elements != NULL) {
		return col->value._array->elements->count;
	}
	if (col->type == VT_LIST && col->value._list != NULL) {
		return (size_t)col->value._list->numberOfElements;
	}
	return 0;
}

static Mvalue* csvGetSeqElement(Mvalue* col, size_t idx) {
	if (col == NULL) return NULL;
	if (col->type == VT_ARRAY && col->value._array != NULL && col->value._array->elements != NULL) {
		if (idx < col->value._array->elements->count) return col->value._array->elements->values[idx];
	} else if (col->type == VT_LIST && col->value._list != NULL) {
		Mlistelement* el = col->value._list->_first;
		size_t cur = 0;
		while (el != NULL) {
			if (cur == idx) return el->_value;
			cur++;
			el = el->_next;
		}
	}
	return NULL;
}

static bool buildCsvTextFromValue(Mstring** outPtr, Mvalue* dataVal, Mmap* opts, Mallocationowner owner) {
	if (dataVal == NULL) return false;

	Mstring *_sDelim = NULL, *_sDec = NULL;
	const char* delimOpt = getMapStringOption(opts, "delimiter", ",", &_sDelim, owner);
	char delimiter = (delimOpt != NULL && delimOpt[0] != '\0') ? delimOpt[0] : ',';

	const char* decOpt = getMapStringOption(opts, "decimal", "", &_sDec, owner);
	char decimalSep = (decOpt != NULL && decOpt[0] != '\0') ? decOpt[0] : (delimiter == ';' ? ',' : '.');

	bool writeHeader = getMapBoolOption(opts, "header", true);

	if (_sDelim) FREE_STRING(_sDelim, owner);
	if (_sDec)   FREE_STRING(_sDec, owner);

	char* oldLocale = setlocale(LC_NUMERIC, NULL);
	char* savedLocale = oldLocale ? strdup(oldLocale) : NULL;
	setlocale(LC_NUMERIC, "C");

	bool ok = false;

	if (dataVal->type == VT_MAP && dataVal->value._map != NULL) {
		Mmap* m = dataVal->value._map;
		size_t numCols = (size_t)m->numberOfElements;
		if (numCols > 0) {
			const char** headers = (const char**)calloc(numCols, sizeof(const char*));
			Mvalue** cols = (Mvalue**)calloc(numCols, sizeof(Mvalue*));
			size_t maxRows = 0;
			size_t c = 0;

			Mmapelement* el = m->_first;
			while (el != NULL && c < numCols) {
				if (el->_variable != NULL && el->_variable->_name != NULL) {
					headers[c] = (const char*)el->_variable->_name->chars;
					cols[c] = el->_variable->_value;
					size_t len = csvGetSeqLength(cols[c]);
					if (len > maxRows) maxRows = len;
					c++;
				}
				el = el->_next;
			}
			numCols = c;

			if (writeHeader) {
				for (size_t i = 0; i < numCols; i++) {
					if (i > 0) *outPtr = string_append_char(*outPtr, delimiter);
					csvAppendField(outPtr, headers[i], delimiter, false);
				}
				*outPtr = string_append_char(*outPtr, '\n');
			}

			for (size_t r = 0; r < maxRows; r++) {
				for (size_t i = 0; i < numCols; i++) {
					if (i > 0) *outPtr = string_append_char(*outPtr, delimiter);
					Mvalue* cell = csvGetSeqElement(cols[i], r);
					csvAppendCellValue(outPtr, cell, delimiter, decimalSep, owner);
				}
				*outPtr = string_append_char(*outPtr, '\n');
			}

			free(headers);
			free(cols);
		}
		ok = true;
	} else if ((dataVal->type == VT_LIST || dataVal->type == VT_ARRAY)) {
		size_t numCols = csvGetSeqLength(dataVal);
		if (numCols > 0) {
			Mvalue** cols = (Mvalue**)calloc(numCols, sizeof(Mvalue*));
			size_t maxRows = 0;
			for (size_t i = 0; i < numCols; i++) {
				cols[i] = csvGetSeqElement(dataVal, i);
				size_t len = csvGetSeqLength(cols[i]);
				if (len > maxRows) maxRows = len;
			}

			for (size_t r = 0; r < maxRows; r++) {
				for (size_t i = 0; i < numCols; i++) {
					if (i > 0) *outPtr = string_append_char(*outPtr, delimiter);
					Mvalue* cell = csvGetSeqElement(cols[i], r);
					csvAppendCellValue(outPtr, cell, delimiter, decimalSep, owner);
				}
				*outPtr = string_append_char(*outPtr, '\n');
			}
			free(cols);
		}
		ok = true;
	} else {
		q2outputError("toCSV()/writeCSV() verwacht een map met kolommen of een 2D lijst/array.");
	}

	if (savedLocale != NULL) {
		setlocale(LC_NUMERIC, savedLocale);
		free(savedLocale);
	}
	return ok;
}

/**
 * @brief M builtin: toCSV(data, opts?) -> Mvalue* (VT_TEXT)
 */
Mvalue* MtoCSV(Mvalue* dataVal, Mvalue* optsValue){DECLARE_OWNER(__LINE__);
	Mvalue* res=NULL;
	Mmap* opts = (optsValue != NULL && optsValue->type == VT_MAP) ? optsValue->value._map : NULL;
	Mstring* _out = owned_string(_getString("'"), owner);
	if (_out != NULL) {
		if (buildCsvTextFromValue(&_out, dataVal, opts, owner))
			res=_getTextValue((char*)string(_out));
		FREE_STRING(_out, owner);
	}else
		q2outputError("Failed to convert the input value to CSV text");
	return res;
}

/**
 * @brief M builtin: writeCSV(filePath, data, opts?) -> Mvalue* (VT_INTEGER: 1 on success, 0 on error)
 */
Mvalue* MwriteCSV(Mvalue* filePathValue, Mvalue* dataVal, Mvalue* optsValue) {DECLARE_OWNER(__LINE__);
	long long result=M_LL_INVALID;
	if (filePathValue!=NULL&&filePathValue->type==VT_TEXT&&filePathValue->value._text!=NULL) {
		Mmap* opts=(optsValue!=NULL&&optsValue->type == VT_MAP?optsValue->value._map:NULL);
		const char* path=(const char*)filePathValue->value._text->_c;
		Mstring* _out=owned_string(__string(), owner);
		if (_out!=NULL){
			if (buildCsvTextFromValue(&_out,dataVal,opts,owner)){
				FILE* fp=fopen(path,"wb");
				if(fp!=NULL){
					const char* csvChars=(const char*)string(_out);
					size_t len=_out->length;
					size_t written = fwrite(csvChars, 1, len, fp);
					fclose(fp);
					if(written!=len){
						result=M_FALSE;
						q2outputMessage(M_ERROR_PREFIX, "Failed to write all bytes to '%s'.\n", path);
					}else
						result=M_TRUE;
				}else
					q2outputMessage(M_ERROR_PREFIX, "Failed to open '%s' to write CSV to.\n", path);
			}else
				q2outputError("Failed to collect the CSV output");
			FREE_STRING(_out,owner);
		}else
			q2outputError("Failed to create string to host the CSV output to write");
	}else
		q2outputError("First argument to writeCSV() not a valid (i.e. text) file path");
	return _getIntegerValue(result);
}
// MDH@21DEC2026 END
