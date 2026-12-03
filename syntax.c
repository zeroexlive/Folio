#include "syntax.h"
#include <string.h>
#include <ctype.h>
static int word(unsigned char c){return isalnum(c)||c=='_'||c>=128;}
static int in(const char*s,size_t n,const char*list){while(*list){while(*list==' ')list++;const char*p=list;while(*list&&*list!=' ')list++;if((size_t)(list-p)==n&&!memcmp(p,s,n))return 1;}return 0;}
static void emit(SynToken*out,size_t cap,size_t*count,size_t a,size_t b,int kind){if(b>a&&*count<cap&&out)out[(*count)++]=(SynToken){(uint32_t)a,(uint32_t)b,(uint8_t)kind};}
static int at(const char*s,size_t n,size_t i,const char*p){size_t k=strlen(p);return i<=n&&k<=n-i&&!memcmp(s+i,p,k);}
uint8_t syntax_line(int mode,const char*s,size_t n,uint8_t state,SynToken*out,size_t cap,size_t*count){*count=0;if(mode==20||mode==0)return 0;int hash=mode==3||mode==9||mode==15||mode==18||mode==19;int cstyle=mode==1||mode==2||mode==4||mode==5||mode==6||mode==7||mode==11||mode==13||mode==14||mode==19||mode==17;size_t i=0;while(i<n){size_t a=i;if(state){const char*end=state==1?"*/":state==2?"\"\"\"":state==3?"'''":state==4?"`":state==5?"-->":state==6?"]]":state==7?"\"":"'";int kind=state==1||state==5||state==6?SYN_COMMENT:SYN_STRING;while(i<n&&!at(s,n,i,end)){if(kind==SYN_STRING&&s[i]=='\\'&&i+1<n)i+=2;else i++;}if(i<n){i+=strlen(end);state=0;}emit(out,cap,count,a,i,kind);continue;}
 unsigned char c=(unsigned char)s[i];if(c==' '||c=='\t'||c=='\r'||c=='\n'){i++;continue;}
 if((cstyle&&at(s,n,i,"//"))||(hash&&c=='#')||((mode==16||mode==17)&&at(s,n,i,"--")&&!at(s,n,i,"--[["))){emit(out,cap,count,i,n,SYN_COMMENT);break;}
 if((cstyle&&at(s,n,i,"/*"))||((mode==10||mode==12)&&at(s,n,i,"<!--"))||(mode==16&&at(s,n,i,"--[["))){const char*end=cstyle&&at(s,n,i,"/*")?"*/":mode==16?"]]":"-->";state=end[0]=='*'?1:end[0]==']'?6:5;i+=state==1?2:4;while(i<n&&!at(s,n,i,end))i++;if(i<n){i+=strlen(end);state=0;}emit(out,cap,count,a,i,SYN_COMMENT);continue;}
 if(mode==3&&(at(s,n,i,"\"\"\"")||at(s,n,i,"'''"))){state=c=='"'?2:3;const char*end=c=='"'?"\"\"\"":"'''";i+=3;while(i<n&&!at(s,n,i,end)){if(s[i]=='\\'&&i+1<n)i+=2;else i++;}if(i<n){i+=3;state=0;}emit(out,cap,count,a,i,SYN_STRING);continue;}
 if(c=='\''||c=='"'||(c=='`'&&(mode==4||mode==5||mode==7||mode==9))){unsigned char quote=c;i++;int closed=0;while(i<n){if(s[i]=='\\'&&i+1<n){i+=2;continue;}if((unsigned char)s[i++]==quote){closed=1;break;}}if(!closed&&(quote=='`'||(i>a&&s[i-1]=='\\')))state=quote=='`'?4:quote=='"'?7:8;emit(out,cap,count,a,i,SYN_STRING);continue;}
 if((mode==1||mode==2)&&c=='#'){emit(out,cap,count,i,n,SYN_PREPROCESSOR);break;}
 if(isdigit(c)){i++;while(i<n&&(word((unsigned char)s[i])||s[i]=='.'))i++;emit(out,cap,count,a,i,SYN_NUMBER);continue;}
 if(word(c)){i++;while(i<n&&word((unsigned char)s[i]))i++;size_t k=i-a;int kind=SYN_TEXT;
  if(in(s+a,k,"if else elif for while do switch case default break continue return goto try catch finally throw except raise yield await async class struct union enum typedef namespace using import from export package const let var fn func def function lambda public private protected static extern inline volatile restrict sizeof typeof match impl trait use mod pub unsafe mut move as in is not and or new delete with pass assert defer select go range self super this true false null nil none None True False NULL then fi end local until repeat begin rescue ensure"))kind=SYN_KEYWORD;
  else if(in(s+a,k,"void bool char short int long float double signed unsigned size_t ssize_t uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t int64_t string str i8 i16 i32 i64 u8 u16 u32 u64 usize isize f32 f64 byte boolean object any number String Object Integer List Map"))kind=SYN_TYPE;
  else {size_t j=i;while(j<n&&(s[j]==' '||s[j]=='\t'))j++;if(j<n&&s[j]=='(')kind=SYN_FUNCTION;}
  if(kind)emit(out,cap,count,a,i,kind);
  continue;}
 if(strchr("+-*/%=<>!&|^~?:.,;()[]{}",c)){i++;emit(out,cap,count,a,i,SYN_OPERATOR);continue;}i++;}
 return state;}
