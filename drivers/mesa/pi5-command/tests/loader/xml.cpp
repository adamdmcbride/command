// Exercise the Mesa CLE version branch with a real error in Expat.
// The guest is freestanding. stdlib.h provides only the required size_t.
#include <expat.h>
#include <stdint.h>
#include "branch.inc"
static_assert(XML_MAJOR_VERSION==2 && XML_MINOR_VERSION==7 && XML_MICRO_VERSION==4);
extern "C" int printf(const char*,...);
extern "C" int check_xml() {
    auto ver=XML_ExpatVersionInfo();
    if(ver.major!=2 || ver.minor!=7 || ver.micro!=4) return 44;
    auto parser=XML_ParserCreate(nullptr);
    if(!parser) return 45;
    const char text[]="<a>\n</b>";
    auto result=XML_Parse(parser,text,sizeof(text)-1,1);
    auto error=XML_GetErrorCode(parser);
    auto line=XML_GetCurrentLineNumber64(parser);
    auto column=XML_GetCurrentColumnNumber64(parser);
    auto index=XML_GetCurrentByteIndex64(parser);
    XML_ParserFree(parser);
    printf("EXPAT_RUNTIME %s line=%lu column=%lu index=%ld error=%d\n",
           XML_ExpatVersion(),line,column,index,int(error));
    return result==XML_STATUS_ERROR && error==XML_ERROR_TAG_MISMATCH &&
           line==2 && column==2 && index==6 ? 0 : 46;
}
