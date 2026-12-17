// Reuse the board fixture's fake register and monitor buses.
#define main waysense_board_fixture_main
#include "waysense_board_tests.cpp"
#undef main

static std::vector<waysense::Reading> sameModelReadings(bool alias){
  FakeChip first,second;
  first.id=second.id=0xD42B;first.base=0x290;second.base=alias?first.base:0x310;second.slot=1;
  first.regs={{0x804F,0x5C},{0x004F,0xA3},{0x4B0,42},{0x4B1,6}};
  second.regs={{0x804F,0x5C},{0x004F,0xA3},{0x4B0,84},{0x4B1,12}};
  auto a=first.io(),b=second.io();int slot=0;
  Io io;
  io.select=[&](int i){slot=i;return (slot?b:a).select(i);};
  const auto monitorIo=[&](WORD port)->Io&{
   return !alias&&(port==second.base+5||port==second.base+6)?b:a;
  };
  io.out=[&](WORD port,BYTE value){
   return port==registerPort(slot)?(slot?b:a).out(port,value):monitorIo(port).out(port,value);
  };
  io.in=[&](WORD port,BYTE& value){return monitorIo(port).in(port,value);};
  io.configIn=[&](BYTE reg,BYTE& value){return (slot?b:a).configIn(reg,value);};
  io.configOut=[&](BYTE reg,BYTE value){return (slot?b:a).configOut(reg,value);};
  io.findBars=[&]{return (slot?b:a).findBars();};
  board::Monitor monitor;monitor.start(L"",temps::Other,&io);
  std::vector<waysense::Reading> rows;monitor.read(rows);
  return rows;
}

int main(){
 // Two configuration ports can expose distinct monitors of the same model, or alias one physical monitor.
 for(bool alias:{false,true}){
  const auto rows=sameModelReadings(alias);
  waysense::Board book;book.update(rows);
  if(alias)check(rows.size()==1&&book.rows().size()==1,"configuration aliases are sampled once");
  else{
   check(book.rows().size()==2,"same-model chips keep independent series");
   if(book.rows().size()==2){
    check(book.rows()[0].last>999&&book.rows()[0].last<1001&&
          book.rows()[1].last>499&&book.rows()[1].last<501,"each Fan 1 keeps its own reading");
    check(rows[0].group.find(L"0x0290")!=std::wstring::npos&&
          rows[1].group.find(L"0x0310")!=std::wstring::npos,"chip identity follows physical address");
   }
  }
 }

 return failures?1:0;
}
