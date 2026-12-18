#include "bem.h"

const KwEntry KWS[] = {{"int", KW_INT},
                       {"uint", KW_UINT},
                       {"bool", KW_BOOL},
                       {"true", KW_TRUE},
                       {"false", KW_FALSE},
                       {"include", KW_INCLUDE},
                       {"const", KW_CONST},
                       {"fn", KW_FN},
                       {"if", KW_IF},
                       {"else", KW_ELSE},
                       {"repeat", KW_REPEAT},
                       {"while", KW_WHILE},
                       {"for", KW_FOR},
                       {"region", KW_REGION},
                       {"output", KW_OUTPUT},
                       {"return", KW_RETURN},
                       {"import", KW_IMPORT},
                       {"export", KW_EXPORT},
                       {"as", KW_AS},
                       {"from", KW_FROM}};

const size_t NKWS = sizeof(KWS) / sizeof(KWS[0]);

Keyword keyword_lookup(const char *text) {
  for (size_t i = 0; i < NKWS; i++)
    if (!strcmp(KWS[i].text, text))
      return KWS[i].kw;
  return KW_NONE;
}