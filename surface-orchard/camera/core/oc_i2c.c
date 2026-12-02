#include "oc_i2c.h"
#include "oc_ov5693.h"
#include <stdio.h>

static int transfer(oc_i2c *b, unsigned op, uint16_t reg, unsigned bytes,
                    uint32_t value, uint32_t *result)
{
    uint64_t in[] = {op,reg,bytes,value}, out = 0;
    uint32_t count = 1;
    kern_return_t rc = IOConnectCallScalarMethod(b->dev->conn, kOCMethodFrontCCI, in, 4, &out, &count);
    if (rc != KERN_SUCCESS || count != 1) {
        fprintf(stderr, "CAMF: sensor transport unavailable (0x%x)\n", rc);
        return -1;
    }
    if (result) *result = (uint32_t)out;
    return 0;
}
int oc_i2c_init(oc_i2c *b, oc_dev *d, unsigned region, uint8_t addr)
{
    if (!d || region != kOCRegionI2C2 || addr != OV5693_I2C_ADDR) return -1;
    b->dev = d;
    return transfer(b,2,0,0,0,NULL);
}
void oc_i2c_print(const oc_i2c *b) { (void)b; puts("  CAMF: VoodooSerial device nub available"); }
int oc_cci_read(oc_i2c *b,uint16_t reg,unsigned bytes,uint32_t *v)
{ return transfer(b,0,reg,bytes,0,v); }
int oc_cci_write(oc_i2c *b,uint16_t reg,unsigned bytes,uint32_t v)
{ return transfer(b,1,reg,bytes,v,NULL); }
int oc_cci_write8(oc_i2c *b,uint16_t reg,uint8_t v) { return oc_cci_write(b,reg,1,v); }
