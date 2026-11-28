#define COMPORT 0x3f8 // com1
//#define COMPORT 0x2f8 // com2
//#define COMPORT 0x3e8 // com3
//#define COMPORT 0x2e8 // com4
//#define COMPORT 0x5f8 // com5
//#define COMPORT 0x4f8 // com6
//#define COMPORT 0x5e8 // com7
//#define COMPORT 0x4e8 // com8

void serial_init();
int serial_received();
char serial_read();
int serial_transmitempty();
void serial_write(char a);
