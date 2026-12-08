#ifndef SST_OPL_PROTOCOL_H
#define SST_OPL_PROTOCOL_H
#define SST_OPL_MAGIC 0x4f504c31U
#define SST_OPL_MAX 1036U
struct sst_opl_request {unsigned int magic,length,size,read;unsigned char cdb[12];};
struct sst_opl_reply {unsigned int magic,error,status,size;};
/* Only INQUIRY and the firmware's bounded OPL2 submit/result operations.
 * No generic USCSI, sector access, reset, format or firmware operations. */
static int sst_opl_request_valid(const struct sst_opl_request *q){
 unsigned int i;
 if(q->magic!=SST_OPL_MAGIC||q->size>SST_OPL_MAX||q->read>1)return 0;
 if(q->length==6&&q->read&&q->size==36){
  const unsigned char inquiry[12]={0x12,0,0,0,36,0,0,0,0,0,0,0};
  for(i=0;i<12;i++)if(q->cdb[i]!=inquiry[i])return 0;
  return 1;
 }
 if(q->length!=10||q->cdb[0]!=0xd9||q->cdb[6]||q->cdb[9]||q->cdb[10]||q->cdb[11])return 0;
 if((((unsigned int)q->cdb[7]<<8)|q->cdb[8])!=q->size)return 0;
 if(q->cdb[1]==0x76&&!q->read)return q->size>=8&&q->size<=1032&&(q->size-8)%4==0;
 if(q->cdb[1]==0x77&&q->read)return q->size>=12&&(q->size-12)%2==0;
 return 0;
}
static int sst_opl_submit_valid(const struct sst_opl_request *q,const unsigned char *data){
 unsigned int i,frames=((unsigned int)data[4]<<8)|data[5];
 if(!sst_opl_request_valid(q)||q->cdb[1]!=0x76||frames>512||data[6]||data[7])return 0;
 for(i=8;i<q->size;i+=4)if(data[i]||data[i+1])return 0;
 return 1;
}
#endif
