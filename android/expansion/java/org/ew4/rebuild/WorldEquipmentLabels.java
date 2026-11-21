package org.ew4.rebuild;


final class WorldEquipmentLabels {
    private WorldEquipmentLabels() {}
    static final String[] REG_NAMES = {
        "空", "弗格森步枪", "骑兵马刀", "战马", "鹰旗", "孙子兵法", "拿破仑法典"
    };
    static final int[] REG_EW4_IDS = {-1, 20, 29, 0, 46, 3, 6};

    static final String[] ORD_NAMES = {
        "无", "骑炮牵引", "强力火药", "高筒行军靴", "骑兵手枪组", "镀金胸甲", "舰船推进器", "混合火药火箭"
    };
    static final int[] ORD_EW4_IDS = {-1, 32, 36, 16, 28, 26, 42, 37};
    static final String[] ORD_COSTS = {
        "", "22金/14工", "34金/24工", "20金/12工", "26金/18工", "24金/16工", "30金/20工", "32金/22工"
    };

    static final String[] CONS_NAMES = {
        "无", "野战军营", "美酒鼓舞", "爆破火药", "急救箱", "混凝土工事"
    };
    static final int[] CONS_EW4_IDS = {-1, 10, 11, 36, 15, 45};
    static final String[] CONS_COSTS = {
        "", "10金/6粮", "12金/8工", "18金/12工", "14金/6工", "10金/5工"
    };

    static final String[] REFORM_NAMES = {
        "军制与兵源编制", "军械与筑城工业", "海军与远洋海运", "参谋部与情报体系"
    };
    static final String[] REFORM_DESCS = {
        "提高精锐编制上限与行军动员稳定性",
        "解锁重火力火药与城塞筑城配备",
        "扩增所有后勤运输干线运力槽位 (+1槽/级)",
        "提升战争迷雾与战略幕僚敌情研判精度"
    };
    static final String[] NAVAL_MISSIONS = {"制海交战", "航线护航", "封锁港口", "海上破交"};

    // All 18 Original EW4 Mobile Unit Types (0..17) with authentic oil-painting recruit cards
}
