"""Exercise only the stable's quote, purchase and resulting world command."""
import re
import subprocess


def run(device,folder,out,host,assets):
    out.mkdir(parents=True,exist_ok=True)
    bank=folder/'stable.ew4save';slot=device.stage(bank);device.show(slot)
    header=device.control("第 1 回合 大不列颠 金币 260 工业 115 ")[0]
    device.tap("地块 5055 豪恩斯洛骑兵营 建筑");device.tap("招募骑兵")
    offer=device.control("轻骑兵 编队 1 金币 ")[0]
    price=re.search(r"金币 (\d+) 工业 (\d+)",offer)
    if not price: raise ValueError("Missing first-grade cavalry quote")
    device.screenshot(out/'quote.png');device.tap("确认购买")
    device.control(f"第 1 回合 大不列颠 金币 {260-int(price[1])} 工业 {115-int(price[2])} ")
    device.control("地块 5055 豪恩斯洛骑兵营 骑兵 兵力 75/75");device.screenshot(out/'recruited.png')
    after=out/'purchased.ew4save';device.save(slot,after)
    subprocess.run([str(host),'compare-world-command',str(assets),str(bank),str(after),'card','5055','17'],check=True)
    print(header,offer,'75/75')
