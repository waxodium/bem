#include "bem.h"

const KwEntry KWS[] = {{"int", KW_INT},
                       {"uint", KW_UINT},
                       {"bool", KW_BOOL},
                       {"byte", KW_BYTE},
                       {"bytes", KW_BYTES},
                       {"true", KW_TRUE},
                       {"false", KW_FALSE},
                       {"read", KW_READ},
                       {"readbits", KW_READBITS},
                       {"include", KW_INCLUDE},
                       {"offset", KW_OFFSET},
                       {"size", KW_SIZE},
                       {"const", KW_CONST},
                       {"fn", KW_FN},
                       {"if", KW_IF},
                       {"else", KW_ELSE},
                       {"repeat", KW_REPEAT},
                       {"while", KW_WHILE},
                       {"for", KW_FOR},
                       {"region", KW_REGION},
                       {"endian", KW_ENDIAN},
                       {"little", KW_LITTLE},
                       {"big", KW_BIG},
                       {"output", KW_OUTPUT},
                       {"write", KW_WRITE},
                       {"writebits", KW_WRITEBITS},
                       {"fill", KW_FILL},
                       {"pad", KW_PAD},
                       {"seek", KW_SEEK},
                       {"skip", KW_SKIP},
                       {"align", KW_ALIGN},
                       {"alignto", KW_ALIGNTO},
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
