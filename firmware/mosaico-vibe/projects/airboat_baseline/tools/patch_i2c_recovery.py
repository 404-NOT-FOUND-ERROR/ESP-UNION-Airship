"""Apply/check the pinned S31 I2C recovery changes without replacing an SDK."""
from pathlib import Path
import argparse
import hashlib

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--idf',type=Path,required=True)
parser.add_argument('--bsp',type=Path,required=True)
args=parser.parse_args()

def patch(path,edits):
    text=path.read_text(encoding='utf-8')
    changed=False
    for before,after in edits:
        if after in text:continue
        if text.count(before)!=1:raise SystemExit(f'I2C patch context mismatch: {path}')
        text=text.replace(before,after,1);changed=True
    if changed:path.write_text(text,encoding='utf-8',newline='\n')
    print(f'I2C recovery {"applied" if changed else "checked"}: {path.name} sha256={hashlib.sha256(path.read_bytes()).hexdigest()}')

driver=args.idf/'components/esp_driver_i2c/i2c_master.c'
patch(driver,[
 ('#if !I2C_LL_SUPPORT_HW_CLR_BUS\n',
  '/* AirBoat S31: bounded GPIO clear avoids the failing hardware clear FSM. */\n#if !I2C_LL_SUPPORT_HW_CLR_BUS || CONFIG_IDF_TARGET_ESP32S31\n'),
 ('    i2c_common_set_pins(handle);\n#else\n',
  '    const bool released = gpio_get_level(handle->scl_num) && gpio_get_level(handle->sda_num);\n    i2c_common_set_pins(handle);\n    if (!released) ret = ESP_ERR_TIMEOUT;\n#else\n'),
 ('#else\n    i2c_ll_master_fsm_rst(hal->dev);\n',
  '#else\n#if CONFIG_IDF_TARGET_ESP32S31\n    /* AirBoat: quiesce repeated ACK interrupts before resetting the S31 FSM. */\n    i2c_ll_disable_intr_mask(hal->dev, I2C_LL_INTR_MASK);\n    i2c_ll_clear_intr_mask(hal->dev, I2C_LL_INTR_MASK);\n#endif\n    i2c_ll_master_fsm_rst(hal->dev);\n'),
])
patch(args.bsp/'components/esp-mosaico-bsp/onboard/subboard.c',[
 ('        .scl_io_num = BSP_SUBBOARD_I2C_SCL,\n        .flags.enable_internal_pullup = true,',
  '        .scl_io_num = BSP_SUBBOARD_I2C_SCL,\n        .glitch_ignore_cnt = 7, /* AirBoat: IDF recommended filter for external wiring. */\n        .flags.enable_internal_pullup = true,'),
])
