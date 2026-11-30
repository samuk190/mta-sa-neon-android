#include "DesktopLuaString.h"
#include "LuaApiExtra.h"
#include "LuaFieldApi.h"
#include "LuaVMStub.h"
#include "ServerWorld.h"
#include "VehicleColorPalette.h"
#include "VehicleSync.h"
#include "WorldNativeBridge.h"
#include "entity/EntityAddTypes.h"
#include "entity/EntityVehicleModels.h"
#include "../gtasa/GameEngine.h"
#include "../gtasa/RemoteVehicle.h"

extern "C" {
#include "lua.h"
#include "lauxlib.h"
}

#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <string>
#include <unordered_map>

namespace WorldRPG::Script {

namespace {

// CVehicleNames.cpp:23-234. szName, then the compatibility alias (szName_replaced) when the desktop
// entry has one. Empty alias is nullptr. Indexed by model - 400.
struct VehicleName {
    const char* name;
    const char* alias;
};

constexpr VehicleName kNames[212] = {
    {"Landstalker", nullptr}, // 400
    {"Bravura", nullptr}, // 401
    {"Buffalo", nullptr}, // 402
    {"Linerunner", nullptr}, // 403
    {"Perennial", nullptr}, // 404
    {"Sentinel", nullptr}, // 405
    {"Dumper", nullptr}, // 406
    {"Fire Truck", nullptr}, // 407
    {"Trashmaster", nullptr}, // 408
    {"Stretch", nullptr}, // 409
    {"Manana", nullptr}, // 410
    {"Infernus", nullptr}, // 411
    {"Voodoo", nullptr}, // 412
    {"Pony", nullptr}, // 413
    {"Mule", nullptr}, // 414
    {"Cheetah", nullptr}, // 415
    {"Ambulance", nullptr}, // 416
    {"Leviathan", nullptr}, // 417
    {"Moonbeam", nullptr}, // 418
    {"Esperanto", nullptr}, // 419
    {"Taxi", nullptr}, // 420
    {"Washington", nullptr}, // 421
    {"Bobcat", nullptr}, // 422
    {"Mr. Whoopee", nullptr}, // 423
    {"BF Injection", nullptr}, // 424
    {"Hunter", nullptr}, // 425
    {"Premier", nullptr}, // 426
    {"Enforcer", nullptr}, // 427
    {"Securicar", nullptr}, // 428
    {"Banshee", nullptr}, // 429
    {"Predator", nullptr}, // 430
    {"Bus", nullptr}, // 431
    {"Rhino", nullptr}, // 432
    {"Barracks", nullptr}, // 433
    {"Hotknife", nullptr}, // 434
    {"Trailer 1", nullptr}, // 435
    {"Previon", nullptr}, // 436
    {"Coach", nullptr}, // 437
    {"Cabbie", nullptr}, // 438
    {"Stallion", nullptr}, // 439
    {"Rumpo", nullptr}, // 440
    {"RC Bandit", nullptr}, // 441
    {"Romero", nullptr}, // 442
    {"Packer", nullptr}, // 443
    {"Monster 1", "Monster"}, // 444
    {"Admiral", nullptr}, // 445
    {"Squalo", nullptr}, // 446
    {"Seasparrow", nullptr}, // 447
    {"Pizzaboy", nullptr}, // 448
    {"Tram", nullptr}, // 449
    {"Trailer 2", nullptr}, // 450
    {"Turismo", nullptr}, // 451
    {"Speeder", nullptr}, // 452
    {"Reefer", nullptr}, // 453
    {"Tropic", nullptr}, // 454
    {"Flatbed", nullptr}, // 455
    {"Yankee", nullptr}, // 456
    {"Caddy", nullptr}, // 457
    {"Solair", nullptr}, // 458
    {"Berkley's RC Van", nullptr}, // 459
    {"Skimmer", nullptr}, // 460
    {"PCJ-600", nullptr}, // 461
    {"Faggio", nullptr}, // 462
    {"Freeway", nullptr}, // 463
    {"RC Baron", nullptr}, // 464
    {"RC Raider", nullptr}, // 465
    {"Glendale", nullptr}, // 466
    {"Oceanic", nullptr}, // 467
    {"Sanchez", nullptr}, // 468
    {"Sparrow", nullptr}, // 469
    {"Patriot", nullptr}, // 470
    {"Quadbike", nullptr}, // 471
    {"Coastguard", nullptr}, // 472
    {"Dinghy", nullptr}, // 473
    {"Hermes", nullptr}, // 474
    {"Sabre", nullptr}, // 475
    {"Rustler", nullptr}, // 476
    {"ZR-350", nullptr}, // 477
    {"Walton", nullptr}, // 478
    {"Regina", nullptr}, // 479
    {"Comet", nullptr}, // 480
    {"BMX", nullptr}, // 481
    {"Burrito", nullptr}, // 482
    {"Camper", nullptr}, // 483
    {"Marquis", nullptr}, // 484
    {"Baggage", nullptr}, // 485
    {"Dozer", nullptr}, // 486
    {"Maverick", nullptr}, // 487
    {"News Chopper", nullptr}, // 488
    {"Rancher", nullptr}, // 489
    {"FBI Rancher", nullptr}, // 490
    {"Virgo", nullptr}, // 491
    {"Greenwood", nullptr}, // 492
    {"Jetmax", nullptr}, // 493
    {"Hotring Racer", nullptr}, // 494
    {"Sandking", nullptr}, // 495
    {"Blista Compact", nullptr}, // 496
    {"Police Maverick", nullptr}, // 497
    {"Boxville", nullptr}, // 498
    {"Benson", nullptr}, // 499
    {"Mesa", nullptr}, // 500
    {"RC Goblin", nullptr}, // 501
    {"Hotring Racer 2", nullptr}, // 502
    {"Hotring Racer 3", nullptr}, // 503
    {"Bloodring Banger", nullptr}, // 504
    {"Rancher Lure", nullptr}, // 505
    {"Super GT", nullptr}, // 506
    {"Elegant", nullptr}, // 507
    {"Journey", nullptr}, // 508
    {"Bike", nullptr}, // 509
    {"Mountain Bike", nullptr}, // 510
    {"Beagle", nullptr}, // 511
    {"Cropduster", nullptr}, // 512
    {"Stuntplane", nullptr}, // 513
    {"Tanker", nullptr}, // 514
    {"Roadtrain", nullptr}, // 515
    {"Nebula", nullptr}, // 516
    {"Majestic", nullptr}, // 517
    {"Buccaneer", nullptr}, // 518
    {"Shamal", nullptr}, // 519
    {"Hydra", nullptr}, // 520
    {"FCR-900", nullptr}, // 521
    {"NRG-500", nullptr}, // 522
    {"HPV1000", nullptr}, // 523
    {"Cement Truck", nullptr}, // 524
    {"Towtruck", nullptr}, // 525
    {"Fortune", nullptr}, // 526
    {"Cadrona", nullptr}, // 527
    {"FBI Truck", nullptr}, // 528
    {"Willard", nullptr}, // 529
    {"Forklift", nullptr}, // 530
    {"Tractor", nullptr}, // 531
    {"Combine Harvester", nullptr}, // 532
    {"Feltzer", nullptr}, // 533
    {"Remington", nullptr}, // 534
    {"Slamvan", nullptr}, // 535
    {"Blade", nullptr}, // 536
    {"Freight", nullptr}, // 537
    {"Streak", nullptr}, // 538
    {"Vortex", nullptr}, // 539
    {"Vincent", nullptr}, // 540
    {"Bullet", nullptr}, // 541
    {"Clover", nullptr}, // 542
    {"Sadler", nullptr}, // 543
    {"Fire Truck Ladder", nullptr}, // 544
    {"Hustler", nullptr}, // 545
    {"Intruder", nullptr}, // 546
    {"Primo", nullptr}, // 547
    {"Cargobob", nullptr}, // 548
    {"Tampa", nullptr}, // 549
    {"Sunrise", nullptr}, // 550
    {"Merit", nullptr}, // 551
    {"Utility Van", nullptr}, // 552
    {"Nevada", nullptr}, // 553
    {"Yosemite", nullptr}, // 554
    {"Windsor", nullptr}, // 555
    {"Monster 2", nullptr}, // 556
    {"Monster 3", nullptr}, // 557
    {"Uranus", nullptr}, // 558
    {"Jester", nullptr}, // 559
    {"Sultan", nullptr}, // 560
    {"Stratum", nullptr}, // 561
    {"Elegy", nullptr}, // 562
    {"Raindance", nullptr}, // 563
    {"RC Tiger", nullptr}, // 564
    {"Flash", nullptr}, // 565
    {"Tahoma", nullptr}, // 566
    {"Savanna", nullptr}, // 567
    {"Bandito", nullptr}, // 568
    {"Freight Train Flatbed", nullptr}, // 569
    {"Streak Train Trailer", nullptr}, // 570
    {"Kart", nullptr}, // 571
    {"Mower", nullptr}, // 572
    {"Dune", nullptr}, // 573
    {"Sweeper", nullptr}, // 574
    {"Broadway", nullptr}, // 575
    {"Tornado", nullptr}, // 576
    {"AT-400", nullptr}, // 577
    {"DFT-30", nullptr}, // 578
    {"Huntley", nullptr}, // 579
    {"Stafford", nullptr}, // 580
    {"BF-400", nullptr}, // 581
    {"Newsvan", nullptr}, // 582
    {"Tug", nullptr}, // 583
    {"Trailer (Tanker Commando)", nullptr}, // 584
    {"Emperor", nullptr}, // 585
    {"Wayfarer", nullptr}, // 586
    {"Euros", nullptr}, // 587
    {"Hotdog", nullptr}, // 588
    {"Club", nullptr}, // 589
    {"Box Freight", nullptr}, // 590
    {"Trailer 3", nullptr}, // 591
    {"Andromada", nullptr}, // 592
    {"Dodo", nullptr}, // 593
    {"RC Cam", nullptr}, // 594
    {"Launch", nullptr}, // 595
    {"Police LS", "Police"}, // 596
    {"Police SF", nullptr}, // 597
    {"Police LV", nullptr}, // 598
    {"Police Ranger", "Ranger"}, // 599
    {"Picador", nullptr}, // 600
    {"S.W.A.T.", nullptr}, // 601
    {"Alpha", nullptr}, // 602
    {"Phoenix", nullptr}, // 603
    {"Glendale Damaged", nullptr}, // 604
    {"Sadler Damaged", "Sadler"}, // 605
    {"Baggage Trailer (covered)", nullptr}, // 606
    {"Baggage Trailer (Uncovered)", nullptr}, // 607
    {"Trailer (Stairs)", nullptr}, // 608
    {"Boxville Mission", nullptr}, // 609
    {"Farm Trailer", nullptr}, // 610
    {"Street Clean Trailer", nullptr}, // 611
};

// CClientVehicleManager.cpp:19-32 (g_ucMaxPassengers). 255 means the model has no published passenger count.
constexpr unsigned char kMaxPassengers[212] = {
    3, 1, 1, 1, 3, 3, 0, 1, 1, 3, 1, 1, 1, 3, 1, 1,
    3, 1, 3, 1, 3, 3, 1, 1, 1, 0, 3, 3, 3, 1, 0, 8,
    0, 1, 1, 255, 1, 8, 3, 1, 3, 0, 1, 1, 1, 3, 0, 1,
    0, 1, 255, 1, 0, 0, 0, 1, 1, 1, 3, 3, 1, 1, 1, 1,
    1, 1, 3, 3, 1, 1, 3, 1, 0, 0, 1, 1, 0, 1, 1, 3,
    1, 0, 3, 3, 0, 0, 0, 3, 1, 1, 3, 1, 3, 0, 1, 1,
    1, 3, 3, 1, 1, 1, 1, 1, 1, 1, 1, 3, 1, 0, 0, 1,
    0, 0, 1, 1, 3, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1,
    1, 3, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 3, 1, 1, 1,
    1, 1, 3, 3, 1, 1, 3, 3, 1, 0, 1, 1, 1, 1, 1, 1,
    3, 3, 1, 1, 0, 1, 3, 3, 0, 255, 1, 0, 0, 1, 0, 1,
    1, 1, 1, 3, 3, 1, 3, 0, 255, 3, 1, 1, 1, 1, 255, 255,
    1, 1, 1, 0, 3, 3, 3, 1, 1, 1, 1, 1, 3, 1, 255, 255,
    255, 3, 255, 255,
};

static_assert(sizeof(kNames) / sizeof(kNames[0]) == 212, "vehicle name table");
static_assert(sizeof(kMaxPassengers) == 212, "passenger table");

// CVehicleUpgrades.cpp:20-36. Index is the upgrade slot.
constexpr const char* kSlotNames[17] = {
    "Hood", "Vent", "Spoiler", "Sideskirt", "Front Bullbars", "Rear Bullbars", "Headlights", "Roof",
    "Nitro", "Hydraulics", "Stereo", "Unknown", "Wheels", "Exhaust", "Front Bumper", "Rear Bumper", "Misc",
};

// CServerModelDefinition.h. Ids at or above this are server-registry models, not GTA file ids.
constexpr uint32_t kServerModelIdMin = 42341;
constexpr uint32_t kServerModelIdMax = 65534;

constexpr bool IsStandardModel(int model) { return model >= 400 && model <= 611; }

// CVehicleNames.cpp:236-244. Index is ucVehicleTypes[model - 400].
constexpr const char* kVehicleTypes[10] = {
    "Automobile", "Plane", "Bike", "Helicopter", "Boat", "Train", "Trailer", "BMX", "Monster Truck", "Quad",
};
// CVehicleNames.cpp:239-244.
constexpr unsigned char kVehicleTypeIndex[212] = {
    0, 0, 0, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 4, 0, 0, 0, 0, 6, 0, 0, 0, 0, 0, 0, 0,
    0, 8, 0, 4, 3, 2, 5, 6, 0, 4, 4, 4, 0, 0, 0, 0, 0, 1, 2, 2, 2, 1, 3, 0, 0, 2, 3, 0, 9, 4, 4, 0, 0, 1, 0, 0, 0, 0, 7, 0, 0, 4, 0,
    0, 3, 3, 0, 0, 0, 0, 4, 0, 0, 0, 3, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 7, 7, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 2, 2, 2, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 5, 5, 1, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 1, 0, 0, 8, 8, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 5, 5, 0,
    0, 8, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 6, 0, 2, 0, 0, 0, 5, 6, 1, 1, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6, 6, 6, 0, 6, 6,
};
static_assert(sizeof(kVehicleTypeIndex) == 212, "vehicle type table");

// stricmp of the desktop name lookup. Names are ASCII.
bool SameName(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        unsigned char ca = static_cast<unsigned char>(*a);
        unsigned char cb = static_cast<unsigned char>(*b);
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
        if (ca != cb) return false;
        ++a;
        ++b;
    }
    return *a == *b;
}

// CVehicleNames::GetVehicleTypeName (CVehicleNames.cpp 288-301) for a stock model.
// A non-stock id has no CModelInfo parent on the phone, so the type name is empty.
const char* VehicleTypeOf(int model) {
    if (!IsStandardModel(model)) return "";
    const unsigned char index = kVehicleTypeIndex[model - 400];
    return index < 10 ? kVehicleTypes[index] : "";
}

// CVehicleNames::GetVehicleName (CVehicleNames.cpp:258-268). Never null: unknown models are "".
const char* VehicleNameOf(int model) {
    if (!IsStandardModel(model)) return "";
    return kNames[model - 400].name;
}

// CVehicleNames::GetVehicleModel (CVehicleNames.cpp:270-286). 0 means no match.
unsigned ModelFromName(const char* name) {
    if (!name || name[0] == '\0') return 0;
    for (unsigned i = 0; i < 212; ++i) {
        if (SameName(name, kNames[i].name) || (kNames[i].alias && SameName(name, kNames[i].alias)))
            return i + 400;
    }
    return 0;
}

// CVehicleUpgrades::GetSlotFromUpgrade (CVehicleUpgrades.cpp:452-555). First matching list wins.
bool Listed(unsigned short us, std::initializer_list<unsigned short> ids) {
    for (unsigned short id : ids) {
        if (us == id) return true;
    }
    return false;
}

bool SlotFromUpgrade(unsigned short us, unsigned char& ucSlot) {
    if (Listed(us, {1011, 1012, 1111, 1112, 1142, 1143, 1144, 1145})) { ucSlot = 0; return true; }
    if (Listed(us, {1004, 1005, 1142, 1143, 1144, 1145})) { ucSlot = 1; return true; }
    if (Listed(us, {1000, 1001, 1002, 1003, 1014, 1015, 1016, 1023, 1049, 1050, 1058, 1060, 1138, 1139, 1146, 1147, 1158, 1162, 1163, 1164})) { ucSlot = 2; return true; }
    if (Listed(us, {1007, 1017, 1026, 1027, 1030, 1031, 1036, 1039, 1040, 1041, 1042, 1047, 1048, 1051, 1052, 1056, 1057, 1062, 1063, 1069, 1070, 1071, 1072, 1090, 1093, 1094, 1095, 1099, 1101, 1102, 1106, 1107, 1108, 1118, 1119, 1120, 1121, 1122, 1124, 1133, 1134, 1137})) { ucSlot = 3; return true; }
    if (Listed(us, {1115, 1116})) { ucSlot = 4; return true; }
    if (Listed(us, {1109, 1110})) { ucSlot = 5; return true; }
    if (Listed(us, {1013, 1024})) { ucSlot = 6; return true; }
    if (Listed(us, {1006, 1032, 1033, 1035, 1038, 1053, 1054, 1055, 1061, 1067, 1068, 1088, 1091, 1103, 1128, 1130, 1131})) { ucSlot = 7; return true; }
    if (Entity::VehicleModels::IsNitroUpgrade(us)) { ucSlot = 8; return true; }
    if (Listed(us, {1087})) { ucSlot = 9; return true; }
    if (Listed(us, {1086})) { ucSlot = 10; return true; }
    if (Listed(us, {1025, 1073, 1074, 1075, 1076, 1077, 1078, 1079, 1080, 1081, 1082, 1083, 1084, 1085, 1096, 1097, 1098})) { ucSlot = 12; return true; }
    if (Listed(us, {1018, 1019, 1020, 1021, 1022, 1028, 1029, 1034, 1037, 1043, 1044, 1045, 1046, 1059, 1064, 1065, 1066, 1089, 1092, 1104, 1105, 1113, 1114, 1126, 1127, 1129, 1132, 1135, 1136})) { ucSlot = 13; return true; }
    if (Listed(us, {1117, 1152, 1153, 1155, 1157, 1160, 1165, 1166, 1169, 1170, 1171, 1172, 1173, 1174, 1175, 1179, 1181, 1182, 1185, 1188, 1189, 1190, 1191})) { ucSlot = 14; return true; }
    if (Listed(us, {1140, 1141, 1148, 1149, 1150, 1151, 1154, 1156, 1159, 1161, 1167, 1168, 1176, 1177, 1178, 1180, 1183, 1184, 1186, 1187, 1192, 1193})) { ucSlot = 15; return true; }
    if (Listed(us, {1100, 1123, 1125})) { ucSlot = 16; return true; }
    return false;
}

// CVehicleUpgrades::GetSlotName (CVehicleUpgrades.cpp:764-770).
const char* SlotName(unsigned char slot) {
    return slot < 17 ? kSlotNames[slot] : "";
}

const char* LuaTypeName(int type) {
    switch (type) {
        case LUA_TNIL: return "nil";
        case LUA_TBOOLEAN: return "boolean";
        case LUA_TLIGHTUSERDATA: return "lightuserdata";
        case LUA_TNUMBER: return "number";
        case LUA_TSTRING: return "string";
        case LUA_TTABLE: return "table";
        case LUA_TFUNCTION: return "function";
        case LUA_TUSERDATA: return "userdata";
        case LUA_TTHREAD: return "thread";
        default: return "none";
    }
}

// Desktop CScriptDebugging::LogWarning prefix plus CScriptArgReader::GetFullErrorMessage.
void LogWarning(const char* text) { LUA_LOGI("WARNING: %s", text); }

void LogFull(const char* function, const char* category, const char* message) {
    char buf[512];
    std::snprintf(buf, sizeof(buf), "%s @ '%s' [%s]", category, function, message);
    LogWarning(buf);
}

// SetTypeError: "Expected <type> at argument N, got <lua type>" and the value when it is a string or number.
void LogTypeError(lua_State* L, const char* function, const char* expected, int index) {
    const int type = lua_type(L, index);
    const char* value = nullptr;
    if (type == LUA_TNUMBER || type == LUA_TSTRING) value = lua_tostring(L, index);
    char buf[512];
    if (value && value[0] != '\0') {
        std::snprintf(buf, sizeof(buf), "Bad argument @ '%s' [Expected %s at argument %d, got %s '%.64s']",
                      function, expected, index, LuaTypeName(type), value);
    } else {
        std::snprintf(buf, sizeof(buf), "Bad argument @ '%s' [Expected %s at argument %d, got %s]", function,
                      expected, index, LuaTypeName(type));
    }
    LogWarning(buf);
}

int Fail(lua_State* L) {
    lua_pushboolean(L, 0);
    return 1;
}

// Element tables {id, element = true} stand in for desktop userdata (see PushElement).
bool IsElementArg(lua_State* L, int index) {
    if (!lua_istable(L, index)) return false;
    lua_getfield(L, index, "element");
    const bool element = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    return element;
}

// CScriptArgReader::ReadUserData<CClientVehicle>. False logs the type error.
bool ReadVehicleModel(lua_State* L, const char* function, int& model) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0) {
        LogTypeError(L, function, "vehicle", 1);
        return false;
    }
    model = ServerWorld::ModelOf(ElementIdOf(L, 1));
    return true;
}

// CScriptArgReader::ReadString. Numbers are accepted and converted, as on desktop.
bool ReadStringArg(lua_State* L, const char* function, std::string& out) {
    const int type = lua_type(L, 1);
    if (type == LUA_TSTRING || type == LUA_TNUMBER) {
        size_t length = 0;
        const char* text = lua_tolstring(L, 1, &length);
        out.assign(text ? text : "", text ? length : 0);
        return true;
    }
    LogTypeError(L, function, "string", 1);
    return false;
}

// CScriptArgReader::ReadNumber<lua_Number> then ReadNumberBounded(0, SERVER_MODEL_ID_MAX).
bool ReadModelArg(lua_State* L, const char* function, uint32_t& model) {
    const int type = lua_type(L, 1);
    if (type != LUA_TNUMBER && type != LUA_TSTRING) {
        LogTypeError(L, function, "number", 1);
        return false;
    }
    if (!lua_isnumber(L, 1)) {
        LogFull(function, "Bad argument", "Expected number, got non-convertible string");
        return false;
    }
    const lua_Number number = lua_tonumber(L, 1);
    if (std::isnan(number)) {
        LogFull(function, "Bad argument", "Expected number, got NaN");
        return false;
    }
    if (!std::isfinite(number) || number < 0.0 || number > static_cast<lua_Number>(kServerModelIdMax)) {
        LogFull(function, "Bad argument", "Expected number within the supported range");
        return false;
    }
    model = static_cast<uint32_t>(number);
    return true;
}

// CScriptArgReader::ReadNumber<unsigned short>. Narrows through int64, then keeps the low 16 bits.
bool ReadUnsignedShortArg(lua_State* L, const char* function, int index, unsigned short& value) {
    const int type = lua_type(L, index);
    if (type != LUA_TNUMBER && type != LUA_TSTRING) {
        LogTypeError(L, function, "number", index);
        return false;
    }
    if (!lua_isnumber(L, index)) {
        LogFull(function, "Bad argument", "Expected number, got non-convertible string");
        return false;
    }
    const lua_Number number = lua_tonumber(L, index);
    if (std::isnan(number)) {
        LogFull(function, "Bad argument", "Expected number, got NaN");
        return false;
    }
    if (number < -static_cast<lua_Number>(FLT_EPSILON)) {
        LogFull(function, "Bad argument", "Expected positive value, got negative");
        return false;
    }
    if (!std::isfinite(number) || number > static_cast<lua_Number>(std::numeric_limits<int64_t>::max())) {
        LogFull(function, "Bad argument", "Expected number within the supported range");
        return false;
    }
    value = static_cast<unsigned short>(static_cast<int64_t>(number));
    return true;
}

// CClientModelManager::ResolveModelID (CClientModelManager.cpp:326-368) with an empty server-model
// map and no native-world pack. Stock GTA ids pass through. Registry ids fail ("invalid model ID").
// CGameSA::IsNativeWorldModelIdReserved is not called: nothing on the phone reserves a model id.
bool ResolveStockModel(uint32_t supplied, uint16_t& runtime) {
    if (supplied >= kServerModelIdMin) return false;
    runtime = static_cast<uint16_t>(supplied);
    return true;
}

// Parent remap (CLuaVehicleDefs.cpp GetVehicleName 1369-1372) reads g_pGame->GetModelInfo.
// That hook is not wired. Stock models have parent 0, so the name is the model's own.
// A non-stock model is left unchanged, which is the null model-info result.
void NoteMissingParent(const char* function, int model) {
    if (IsStandardModel(model)) return;
    LUA_LOGI("DIAG %s: CModelInfo::GetParentID not wired, model %d", function, model);
}

// getVehicleMaxPassengers(vehicle or model). CLuaVehicleDefs.cpp:652-690.
// Passenger counts: CClientVehicleManager::GetMaxPassengerCount (CClientVehicleManager.cpp:497-509).
int GetVehicleMaxPassengers(lua_State* L) {
    int model = -1;
    if (IsElementArg(L, 1)) {
        if (!ReadVehicleModel(L, "getVehicleMaxPassengers", model)) return Fail(L);
    } else {
        uint32_t supplied = 0;
        if (!ReadModelArg(L, "getVehicleMaxPassengers", supplied)) return Fail(L);
        uint16_t runtime = 0;
        if (!ResolveStockModel(supplied, runtime)) {
            LogFull("getVehicleMaxPassengers", "Bad usage", "invalid model ID");
            return Fail(L);
        }
        model = runtime;
    }

    // CClientVehicleManager::IsValidModel (CClientVehicleManager.cpp:442-453) asks CModelInfo::IsVehicle.
    // Every stock id 400-611 is a vehicle, so that check passes. A native id outside that range is
    // not a vehicle. A stored custom id has no model info on the phone, so it fails the same way.
    if (!IsStandardModel(model)) {
        if (model < 0 || model > 611)
            LUA_LOGI("DIAG getVehicleMaxPassengers: CModelInfo::IsVehicle not wired, model %d", model);
        return Fail(L);
    }
    const unsigned char count = kMaxPassengers[model - 400];
    if (count == 0xFF) return Fail(L);
    // Desktop pushes with lua_pushnumber. This VM is Lua 5.3, where a whole count is an integer.
    lua_pushinteger(L, count);
    return 1;
}

// getVehicleModelFromName(name). CLuaVehicleDefs.cpp:604-626 and
// CStaticFunctionDefinitions::GetVehicleModelFromName (CStaticFunctionDefinitions.cpp:2855-2867).
int GetVehicleModelFromName(lua_State* L) {
    std::string name;
    if (!ReadStringArg(L, "getVehicleModelFromName", name)) return Fail(L);
    const unsigned model = ModelFromName(name.c_str());
    if (model == 0) return Fail(L);
    // Desktop pushes with lua_pushnumber. This VM is Lua 5.3, where a model id is an integer.
    lua_pushinteger(L, model);
    return 1;
}

// getVehicleName(vehicle). CLuaVehicleDefs.cpp:1360-1386.
int GetVehicleName(lua_State* L) {
    int model = -1;
    if (!ReadVehicleModel(L, "getVehicleName", model)) return Fail(L);
    NoteMissingParent("getVehicleName", model);
    lua_pushstring(L, VehicleNameOf(model));
    return 1;
}

// getVehicleNameFromModel(model). CLuaVehicleDefs.cpp:1607-1642 and
// CStaticFunctionDefinitions::GetVehicleNameFromModel (CStaticFunctionDefinitions.cpp:2887-2891).
int GetVehicleNameFromModel(lua_State* L) {
    uint32_t supplied = 0;
    if (!ReadModelArg(L, "getVehicleNameFromModel", supplied)) return Fail(L);
    uint16_t runtime = 0;
    if (!ResolveStockModel(supplied, runtime)) {
        LogFull("getVehicleNameFromModel", "Bad usage", "invalid model ID");
        return Fail(L);
    }
    // Non-stock native ids are not vehicles, so the CModelInfo parent remap (lines 1620-1629)
    // does not change the model. Registry ids already failed ResolveStockModel above.
    const char* name = VehicleNameOf(runtime);
    if (name[0] == '\0') return Fail(L);
    lua_pushstring(L, name);
    return 1;
}

// getVehicleType(vehicle or model). CLuaVehicleDefs.cpp:455-487 and
// CVehicleNames::GetVehicleTypeName (CVehicleNames.cpp 288-301).
int GetVehicleType(lua_State* L) {
    int model = -1;
    if (IsElementArg(L, 1)) {
        if (!ReadVehicleModel(L, "getVehicleType", model)) return Fail(L);
    } else {
        uint32_t supplied = 0;
        if (!ReadModelArg(L, "getVehicleType", supplied)) return Fail(L);
        uint16_t runtime = 0;
        if (!ResolveStockModel(supplied, runtime)) {
            LogFull("getVehicleType", "Bad usage", "invalid model ID");
            return Fail(L);
        }
        model = runtime;
    }
    NoteMissingParent("getVehicleType", model);
    lua_pushstring(L, VehicleTypeOf(model));
    return 1;
}

// getVehicleUpgradeSlotName(slot or upgrade). CLuaVehicleDefs.cpp:953-988 and
// CStaticFunctionDefinitions::GetVehicleUpgradeSlotName (CStaticFunctionDefinitions.cpp:2869-2885).
int GetVehicleUpgradeSlotName(lua_State* L) {
    unsigned short number = 0;
    if (!ReadUnsignedShortArg(L, "getVehicleUpgradeSlotName", 1, number)) return Fail(L);
    if (number < 17) {
        lua_pushstring(L, SlotName(static_cast<unsigned char>(number)));
        return 1;
    }
    if (number >= 1000 && number <= 1193) {
        unsigned char slot = 0;
        if (SlotFromUpgrade(number, slot)) {
            const char* name = SlotName(slot);
            if (name[0] != '\0') {
                lua_pushstring(L, name);
                return 1;
            }
        }
        return Fail(L);
    }
    // CScriptDebugging::LogBadPointer (CScriptDebugging.cpp:194-199), argument 1.
    char buf[128];
    std::snprintf(buf, sizeof(buf), "Bad 'slot/upgrade' pointer @ 'getVehicleUpgradeSlotName'(1)");
    LogWarning(buf);
    return Fail(L);
}

// Desktop CClientVehicle::GetOccupant (CClientVehicle.cpp:1884-1897). The local player is the
// occupant of the native seat the game reports; other peds come from the seat table (see PedOccupiedVehicle
// in LuaPedApi.cpp). A ped that left the session is not returned.
uint32_t VehicleOccupant(uint32_t vehicleId, unsigned seat) {
    if (seat > 8) return 0;
    uint32_t ped = 0;
    WorldRPG::Game::LocalCarState localCar;
    const bool localHere = WorldRPG::Game::LocalVehicleId() == vehicleId;
    const unsigned localSeat = localHere && WorldRPG::Game::CopyLocalCar(localCar) ? localCar.seat : 0;
    if (localHere && seat == localSeat) {
        ped = ServerWorld::LocalPlayer();
    } else if (!WorldRPG::RemoteVehicle::FindSeatOccupant(vehicleId, static_cast<uint8_t>(seat), ped)) {
        return 0;
    }
    if (ped == 0 || ped == 0xFFFFFFFFu) return 0;
    if (ped == ServerWorld::LocalPlayer() && !(localHere && seat == localSeat)) return 0;
    const char* kind = ServerWorld::ElementKindName(ped);
    if (std::strcmp(kind, "player") != 0 && std::strcmp(kind, "ped") != 0) return 0;
    return ped;
}

// getVehicleOccupant(vehicle [, seat = 0]). CLuaVehicleDefs.cpp:692-714.
int GetVehicleOccupant(lua_State* L) {
    int model = 0;
    if (!ReadVehicleModel(L, "getVehicleOccupant", model)) return Fail(L);
    // ReadIfNextIsNumber: a number or a numeric string, otherwise seat 0.
    unsigned seat = 0;
    if (lua_isnumber(L, 2)) {
        const lua_Number raw = lua_tonumber(L, 2);
        if (!(raw >= 0 && raw <= 8)) return Fail(L);
        seat = static_cast<unsigned>(raw);
    }
    const uint32_t ped = VehicleOccupant(ElementIdOf(L, 1), seat);
    if (ped == 0) return Fail(L);
    PushElement(L, ped);
    return 1;
}

// getVehicleOccupants(vehicle). CLuaVehicleDefs.cpp:716-755: a table keyed by seat, or false
// when the model has no seats.
int GetVehicleOccupants(lua_State* L) {
    int model = 0;
    if (!ReadVehicleModel(L, "getVehicleOccupants", model)) return Fail(L);
    const unsigned char maxPassengers = IsStandardModel(model) ? kMaxPassengers[model - 400] : 255;
    if (maxPassengers == 255) return Fail(L);
    const uint32_t vehicle = ElementIdOf(L, 1);
    lua_newtable(L);
    for (unsigned seat = 0; seat <= maxPassengers; ++seat) {
        const uint32_t ped = VehicleOccupant(vehicle, seat);
        if (ped == 0) continue;
        lua_pushinteger(L, seat);
        PushElement(L, ped);
        lua_settable(L, -3);
    }
    return 1;
}

// getVehicleController(vehicle). CLuaVehicleDefs.cpp:757-777 and CClientVehicle::GetControllingPlayer
// (CClientVehicle.cpp:1899-1930): the driver. The towing-vehicle and train-chain walks are not
// ported (no tow link or chain is stored), so a towed vehicle reports its own driver only.
int GetVehicleController(lua_State* L) {
    int model = 0;
    if (!ReadVehicleModel(L, "getVehicleController", model)) return Fail(L);
    const uint32_t ped = VehicleOccupant(ElementIdOf(L, 1), 0);
    if (ped == 0) return Fail(L);
    PushElement(L, ped);
    return 1;
}

// CClientVehicle fields that exist before the GTA vehicle is created
// (CClientVehicle.cpp:150-190). The native body write stays DIAG.
struct VehicleFlags {
    bool engine = false;
    unsigned char overrideLights = 0;
    unsigned char paintjob = 3;
    std::string plate;
    bool damageProof = false;
    bool fuelExplodable = true;
    bool frozen = false;
    bool landingGearDown = true;
    bool sirensOn = false;
    bool taxiLight = false;
    bool tyresCanBurst = true;
    float dirt = 0.f;
    bool damageReady = false;
    unsigned char doors[6] = {};
    unsigned char wheels[4] = {};
    unsigned char panels[7] = {};
    unsigned char lights[4] = {};
    bool blown = false;
    bool onGround = false;
    float turnX = 0.f;
    float turnY = 0.f;
    float turnZ = 0.f;
    float gravityX = 0.f;
    float gravityY = 0.f;
    float gravityZ = -1.f;
    unsigned char headR = 255;
    unsigned char headG = 255;
    unsigned char headB = 255;
    float heliRotor = 0.f;
    bool derailed = false;
    bool derailable = true;
    bool trainDirection = false;
    float trainSpeed = 0.f;
    float trainPosition = -1.f;
    uint8_t trainTrack = 0;
    bool chainEngine = false;
    Entity::VehicleHandlingSync handling;
    Entity::VehicleHandlingSync originalHandling;
    int nitroCount = -1;       // -1 = derive default count from installed nitro upgrade (1008->5, 1009->2, 1010->10)
    float nitroLevel = 1.f;
    bool nitroActivated = false;
    unsigned char variant = 255;
    unsigned char variant2 = 255;
    float wheelScale = 1.f;
    bool smokeTrail = false;
    unsigned short adjustable = 0;
    float turretH = 0.f;
    float turretV = 0.f;
    float doorRatio[6] = {};
    bool heliBlades = true;
    bool windows[7] = {};
    float planeRotor = 0.f;
    bool parkingBrake = false;
    bool doorsUndamageable = false;
    bool loadCollision = false;
    uint32_t towed = 0;
    uint32_t towedBy = 0;
    unsigned short upgrades[17] = {};
    unsigned char sirenCount = 0;
    unsigned char sirenType = 0;
    bool siren360 = false;
    bool sirenLos = true;
    bool sirenRandom = true;
    bool sirenSilent = false;
    bool rotorState = true;
    struct SirenPoint {
        float x = 0.f;
        float y = 0.f;
        float z = 0.f;
        unsigned char r = 0;
        unsigned char g = 0;
        unsigned char b = 0;
        unsigned char a = 255;
        unsigned minAlpha = 0;
    };
    SirenPoint sirenPoints[8] = {};
};

std::mutex g_vehicleFlagsLock;
std::unordered_map<uint32_t, VehicleFlags> g_vehicleFlags;

void NoteNativeVehicleGap() {
    static bool noted = false;
    if (noted) return;
    noted = true;
    LUA_LOGI("DIAG vehicle script state: CVehicle is not written; the client element fields are stored");
}

VehicleFlags CopyFlags(uint32_t id) {
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    return g_vehicleFlags[id];
}

void UpdateFlags(uint32_t id, const VehicleFlags& flags) {
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id] = flags;
}

bool VehicleFrozenOf(uint32_t id) {
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return false;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    const auto found = g_vehicleFlags.find(id);
    return found != g_vehicleFlags.end() && found->second.frozen;
}

bool HasModel(int model, std::initializer_list<int> ids) {
    for (int id : ids) if (model == id) return true;
    return false;
}

// CClientVehicleManager::HasSirens, gentable_vehattr.cpp:40-54.
bool ModelHasSirens(int model) {
    return HasModel(model, {523, 407, 544, 416, 427, 490, 528, 596, 597, 598, 599, 601, 423, 432, 433});
}

// CClientVehicleManager::HasLandingGears, gentable_vehattr.cpp:56-61.
bool ModelHasLandingGears(int model) {
    return HasModel(model, {592, 577, 553, 476, 519, 520});
}

// CClientVehicle::DoCheckHasLandingGear (CClientVehicle.cpp:2662-2667).
bool ModelHasLandingGearBody(int model) {
    return HasModel(model, {592, 577, 553, 476, 519, 520, 513});
}

int FailNil(lua_State* L) {
    lua_pushnil(L);
    return 1;
}

bool ReadElement(lua_State* L, const char* function, uint32_t& id) {
    if (!IsElementArg(L, 1)) {
        LogTypeError(L, function, "element", 1);
        return false;
    }
    id = ElementIdOf(L, 1);
    return true;
}

bool ReadBoolArg(lua_State* L, const char* function, int index, bool& out) {
    if (lua_type(L, index) != LUA_TBOOLEAN) {
        LogTypeError(L, function, "bool", index);
        return false;
    }
    out = lua_toboolean(L, index) != 0;
    return true;
}

bool ReadByteArg(lua_State* L, const char* function, int index, unsigned char& out) {
    const int type = lua_type(L, index);
    if (type != LUA_TNUMBER && type != LUA_TSTRING) {
        LogTypeError(L, function, "number", index);
        return false;
    }
    if (!lua_isnumber(L, index)) {
        LogFull(function, "Bad argument", "Expected number, got non-convertible string");
        return false;
    }
    const lua_Number number = lua_tonumber(L, index);
    if (std::isnan(number)) {
        LogFull(function, "Bad argument", "Expected number, got NaN");
        return false;
    }
    if (number < -static_cast<lua_Number>(FLT_EPSILON)) {
        LogFull(function, "Bad argument", "Expected positive value, got negative");
        return false;
    }
    if (!std::isfinite(number) || number > static_cast<lua_Number>(std::numeric_limits<int64_t>::max())) {
        LogFull(function, "Bad argument", "Expected number within the supported range");
        return false;
    }
    out = static_cast<unsigned char>(static_cast<int64_t>(number));
    return true;
}

bool ReadScriptStringArg(lua_State* L, const char* function, int index, std::string& out) {
    const int type = lua_type(L, index);
    if (type == LUA_TNUMBER) {
        out = DesktopNumberText(L, index);
        return true;
    }
    if (type != LUA_TSTRING) {
        LogTypeError(L, function, "string", index);
        return false;
    }
    size_t length = 0;
    const char* text = lua_tolstring(L, index, &length);
    out.assign(text ? text : "", text ? length : 0);
    return true;
}

std::string ParserError(lua_State* L, const char* function, const char* expected, int index) {
    const int type = lua_type(L, index);
    const char* value = nullptr;
    if (type == LUA_TNUMBER || type == LUA_TSTRING) value = lua_tostring(L, index);
    char buf[512];
    if (value && value[0] != '\0') {
        std::snprintf(buf, sizeof(buf), "Bad argument @ '%s' [Expected %s at argument %d, got %s '%.64s']",
                      function, expected, index, LuaTypeName(type), value);
    } else {
        std::snprintf(buf, sizeof(buf), "Bad argument @ '%s' [Expected %s at argument %d, got %s]", function,
                      expected, index, LuaTypeName(type));
    }
    return buf;
}

bool ReadVehicleId(lua_State* L, const char* function, uint32_t& id, int& model) {
    if (!ReadVehicleModel(L, function, model)) return false;
    id = ElementIdOf(L, 1);
    return true;
}

int IsVehicleLocked(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "isVehicleLocked", id, model)) return FailNil(L);
    (void)model;
    lua_pushboolean(L, ServerWorld::VehicleDoorLockMode(id) != 1);
    return 1;
}

int SetVehicleLocked(lua_State* L) {
    uint32_t id = 0;
    bool locked = false;
    if (!ReadElement(L, "setVehicleLocked", id)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleLocked", 2, locked)) return Fail(L);
    const int mode = locked ? 2 : 1;
    const bool ok = ServerWorld::SetVehicleDoorLockMode(id, mode);
    if (ok) WorldNative::SetVehicleDoorLockMode(id, mode);
    lua_pushboolean(L, ok);
    return 1;
}

int GetVehicleDoorLockMode(lua_State* L) {
    int model = 0;
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "getVehicleDoorLockMode", "vehicle", 1).c_str());
    (void)model;
    lua_pushnumber(L, ServerWorld::VehicleDoorLockMode(ElementIdOf(L, 1)));
    return 1;
}

int SetVehicleDoorLockMode(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleDoorLockMode", "vehicle", 1).c_str());
    if (!lua_isnumber(L, 2)) return luaL_error(L, "%s", ParserError(L, "setVehicleDoorLockMode", "number", 2).c_str());
    const lua_Number number = lua_tonumber(L, 2);
    if (std::isnan(number))
        return luaL_error(L, "Bad argument @ 'setVehicleDoorLockMode' [Expected number at argument 2, got NaN]");
    if (std::isinf(number) || number < -2147483648.0 || number >= 2147483648.0)
        return luaL_error(L, "Bad argument @ 'setVehicleDoorLockMode' [Expected number within the destination type range at argument 2, got out-of-range number]");
    const int mode = static_cast<int>(number);
    if (mode < 1 || mode > 6) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const uint32_t id = ElementIdOf(L, 1);
    const bool ok = ServerWorld::SetVehicleDoorLockMode(id, mode);
    if (ok) WorldNative::SetVehicleDoorLockMode(id, mode);
    lua_pushboolean(L, ok);
    return 1;
}

int GetVehicleEngineState(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleEngineState", id, model)) return Fail(L);
    (void)model;
    Game::HostedCar traffic;
    lua_pushboolean(L, Game::CopyTrafficVehicleState(id, traffic) ? traffic.engineOn : CopyFlags(id).engine);
    return 1;
}

int SetVehicleEngineState(lua_State* L) {
    uint32_t id = 0;
    bool on = false;
    if (!ReadElement(L, "setVehicleEngineState", id)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleEngineState", 2, on)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    Game::SetTrafficVehicleEngine(id, on);
    WorldNative::SetVehicleEngineState(id, on);
    auto flags = CopyFlags(id);
    flags.engine = on;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleOverrideLights(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleOverrideLights", id, model)) return Fail(L);
    (void)model;
    lua_pushnumber(L, CopyFlags(id).overrideLights);
    return 1;
}

int SetVehicleOverrideLights(lua_State* L) {
    uint32_t id = 0;
    unsigned char lights = 0;
    if (!ReadElement(L, "setVehicleOverrideLights", id)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleOverrideLights", 2, lights)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0 || lights > 2) return Fail(L);
    WorldNative::SetVehicleOverrideLights(id, lights);
    auto flags = CopyFlags(id);
    flags.overrideLights = lights;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehiclePaintjob(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehiclePaintjob", id, model)) return Fail(L);
    (void)model;
    lua_pushnumber(L, CopyFlags(id).paintjob);
    return 1;
}

int SetVehiclePaintjob(lua_State* L) {
    uint32_t id = 0;
    unsigned char paint = 0;
    if (!ReadElement(L, "setVehiclePaintjob", id)) return Fail(L);
    if (!ReadByteArg(L, "setVehiclePaintjob", 2, paint)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    auto flags = CopyFlags(id);
    if (paint > 3 || paint == flags.paintjob) return Fail(L);
    WorldNative::SetVehiclePaintjob(id, paint);
    flags.paintjob = paint;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehiclePlateText(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehiclePlateText", id, model)) return Fail(L);
    (void)model;
    const std::string plate = CopyFlags(id).plate;
    if (plate.empty()) return Fail(L);
    lua_pushlstring(L, plate.data(), plate.size());
    return 1;
}

int SetVehiclePlateText(lua_State* L) {
    uint32_t id = 0;
    std::string text;
    if (!ReadElement(L, "setVehiclePlateText", id)) return Fail(L);
    if (!ReadScriptStringArg(L, "setVehiclePlateText", 2, text)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    if (text.size() > 8) text.resize(8);
    auto flags = CopyFlags(id);
    if (text == flags.plate) return Fail(L);
    NoteNativeVehicleGap();
    flags.plate = std::move(text);
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int IsVehicleDamageProof(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "isVehicleDamageProof", id, model)) return Fail(L);
    (void)model;
    lua_pushboolean(L, CopyFlags(id).damageProof ? 1 : 0);
    return 1;
}

int SetVehicleDamageProof(lua_State* L) {
    uint32_t id = 0;
    bool proof = false;
    if (!ReadElement(L, "setVehicleDamageProof", id)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleDamageProof", 2, proof)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    WorldNative::SetVehiclePhysicalProofs(id, proof, proof, proof, proof, proof);
    auto flags = CopyFlags(id);
    flags.damageProof = proof;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int IsVehicleFuelTankExplodable(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "isVehicleFuelTankExplodable", id, model)) return Fail(L);
    (void)model;
    lua_pushboolean(L, CopyFlags(id).fuelExplodable ? 1 : 0);
    return 1;
}

int SetVehicleFuelTankExplodable(lua_State* L) {
    uint32_t id = 0;
    bool explodable = false;
    if (!ReadElement(L, "setVehicleFuelTankExplodable", id)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleFuelTankExplodable", 2, explodable)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.fuelExplodable = explodable;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int IsVehicleFrozen(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "isVehicleFrozen", id, model)) return Fail(L);
    (void)model;
    lua_pushboolean(L, CopyFlags(id).frozen ? 1 : 0);
    return 1;
}

int SetVehicleFrozen(lua_State* L) {
    uint32_t id = 0;
    bool frozen = false;
    if (!ReadElement(L, "setVehicleFrozen", id)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleFrozen", 2, frozen)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    Game::RpcSetFrozen(id, frozen);
    SetElementFrozenField(id, frozen);
    auto flags = CopyFlags(id);
    flags.frozen = frozen;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleLandingGearDown(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleLandingGearDown", id, model)) return FailNil(L);
    if (!ModelHasLandingGears(model)) return FailNil(L);
    lua_pushboolean(L, CopyFlags(id).landingGearDown ? 1 : 0);
    return 1;
}

int SetVehicleLandingGearDown(lua_State* L) {
    uint32_t id = 0;
    bool down = false;
    if (!ReadElement(L, "setVehicleLandingGearDown", id)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleLandingGearDown", 2, down)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    const int model = ServerWorld::ModelOf(id);
    auto flags = CopyFlags(id);
    if (!ModelHasLandingGearBody(model) || down == flags.landingGearDown) return Fail(L);
    NoteNativeVehicleGap();
    flags.landingGearDown = down;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleSirensOn(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleSirensOn", id, model)) return FailNil(L);
    const VehicleFlags flags = CopyFlags(id);
    if (!ModelHasSirens(model) && flags.sirenCount == 0) return FailNil(L);
    lua_pushboolean(L, flags.sirensOn ? 1 : 0);
    return 1;
}

int SetVehicleSirensOn(lua_State* L) {
    uint32_t id = 0;
    bool on = false;
    if (!ReadElement(L, "setVehicleSirensOn", id)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleSirensOn", 2, on)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    const int model = ServerWorld::ModelOf(id);
    auto flags = CopyFlags(id);
    if (!ModelHasSirens(model) || on == flags.sirensOn) return Fail(L);
    WorldNative::SetVehicleSirensOn(id, on);
    flags.sirensOn = on;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int IsVehicleTaxiLightOn(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "isVehicleTaxiLightOn", id, model)) return Fail(L);
    if ((model == 420 || model == 438) && CopyFlags(id).taxiLight) {
        lua_pushboolean(L, 1);
        return 1;
    }
    return Fail(L);
}

int SetVehicleTaxiLightOn(lua_State* L) {
    uint32_t id = 0;
    bool on = false;
    if (!ReadElement(L, "setVehicleTaxiLightOn", id)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleTaxiLightOn", 2, on)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    const int model = ServerWorld::ModelOf(id);
    if (model != 420 && model != 438) return Fail(L);
    WorldNative::SetVehicleTaxiLightOn(id, on);
    auto flags = CopyFlags(id);
    flags.taxiLight = on;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleTyresCanBurst(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "getVehicleTyresCanBurst", "vehicle", 1).c_str());
    lua_pushboolean(L, CopyFlags(ElementIdOf(L, 1)).tyresCanBurst ? 1 : 0);
    return 1;
}

int SetVehicleTyresCanBurst(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleTyresCanBurst", "vehicle", 1).c_str());
    if (lua_type(L, 2) != LUA_TBOOLEAN) return luaL_error(L, "%s", ParserError(L, "setVehicleTyresCanBurst", "boolean", 2).c_str());
    const uint32_t id = ElementIdOf(L, 1);
    const bool canBurst = lua_toboolean(L, 2) != 0;
    WorldNative::SetVehicleTyresCanBurst(id, canBurst);
    auto flags = CopyFlags(id);
    flags.tyresCanBurst = canBurst;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

bool IsTrainModel(int model) { return std::strcmp(VehicleTypeOf(model), "Train") == 0; }

bool IsHeliModel(int model) { return std::strcmp(VehicleTypeOf(model), "Helicopter") == 0; }

bool IsPlaneModel(int model) { return std::strcmp(VehicleTypeOf(model), "Plane") == 0; }

bool MissingDoorModel(int model) {
    return HasModel(model, {424, 441, 457, 465, 485, 486, 501, 504, 530, 531, 539, 564, 568, 571, 572, 471, 594});
}

bool DoorWriteBlocked(int model) {
    return HasModel(model, {424, 441, 457, 465, 485, 486, 501, 530, 531, 564, 568, 571, 572, 594});
}

void PrepareDamage(VehicleFlags& flags, int model) {
    if (flags.damageReady) return;
    flags.damageReady = true;
    if (!MissingDoorModel(model)) return;
    for (unsigned char& door : flags.doors) door = 4;
    flags.doors[0] = flags.doors[1] = 0;
}

bool ReadFinite(lua_State* L, const char* function, int index, double& out) {
    if (!lua_isnumber(L, index)) {
        LogTypeError(L, function, "number", index);
        return false;
    }
    const lua_Number number = lua_tonumber(L, index);
    if (std::isnan(number)) {
        LogFull(function, "Bad argument", "Expected number, got NaN");
        return false;
    }
    out = static_cast<double>(number);
    return true;
}

bool ReadOptionalSigned(lua_State* L, const char* function, int index, int fallback, int& out) {
    const int type = lua_type(L, index);
    if (type == LUA_TNONE || type == LUA_TNIL) {
        out = fallback;
        return true;
    }
    double number = 0;
    if (!ReadFinite(L, function, index, number)) return false;
    if (!std::isfinite(number) || number < -2147483648.0 || number >= 2147483648.0) {
        LogFull(function, "Bad argument", "Expected number within the supported range");
        return false;
    }
    out = static_cast<int>(number);
    return true;
}

int WheelIndex(lua_State* L, const char* function, int& wheel) {
    if (lua_type(L, 2) == LUA_TSTRING) {
        const char* text = lua_tostring(L, 2);
        if (std::strcmp(text, "front_left") == 0) wheel = 0;
        else if (std::strcmp(text, "rear_left") == 0) wheel = 1;
        else if (std::strcmp(text, "front_right") == 0) wheel = 2;
        else if (std::strcmp(text, "rear_right") == 0) wheel = 3;
        else {
            LogTypeError(L, function, "wheel-position", 2);
            return Fail(L);
        }
        return 0;
    }
    if (!lua_isnumber(L, 2)) {
        LogTypeError(L, function, "wheel-position", 2);
        return Fail(L);
    }
    const lua_Number number = lua_tonumber(L, 2);
    if (number < 0 || number > 3 || !std::isfinite(number)) {
        LogTypeError(L, function, "wheel-position", 2);
        return Fail(L);
    }
    wheel = static_cast<int>(number);
    return 0;
}

int GetVehicleDoorState(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    unsigned char door = 0;
    if (!ReadVehicleId(L, "getVehicleDoorState", id, model)) return Fail(L);
    if (!ReadByteArg(L, "getVehicleDoorState", 2, door)) return Fail(L);
    auto flags = CopyFlags(id);
    PrepareDamage(flags, model);
    UpdateFlags(id, flags);
    lua_pushnumber(L, door < 6 ? flags.doors[door] : 0);
    return 1;
}

int SetVehicleDoorState(lua_State* L) {
    uint32_t id = 0;
    unsigned char door = 0;
    unsigned char state = 0;
    bool flying = true;
    if (!ReadElement(L, "setVehicleDoorState", id)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleDoorState", 2, door)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleDoorState", 3, state)) return Fail(L);
    if (lua_type(L, 4) != LUA_TNONE && lua_type(L, 4) != LUA_TNIL && !ReadBoolArg(L, "setVehicleDoorState", 4, flying)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    const int model = ServerWorld::ModelOf(id);
    if (door >= 6 || DoorWriteBlocked(model)) return Fail(L);
    const bool nativeApplied = WorldNative::SetVehicleDoorState(id, door, state);
    if (!nativeApplied) NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    PrepareDamage(flags, model);
    flags.doors[door] = state;
    UpdateFlags(id, flags);
    (void)flying;
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleLightState(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    unsigned char light = 0;
    if (!ReadVehicleId(L, "getVehicleLightState", id, model)) return Fail(L);
    if (!ReadByteArg(L, "getVehicleLightState", 2, light)) return Fail(L);
    (void)model;
    lua_pushnumber(L, light < 4 ? CopyFlags(id).lights[light] : 0);
    return 1;
}

int SetVehicleLightState(lua_State* L) {
    uint32_t id = 0;
    unsigned char light = 0;
    unsigned char state = 0;
    if (!ReadElement(L, "setVehicleLightState", id)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleLightState", 2, light)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleLightState", 3, state)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0 || light >= 4) return Fail(L);
    if (!WorldNative::SetVehicleLightState(id, light, state)) NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.lights[light] = state;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehiclePanelState(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    unsigned char panel = 0;
    if (!ReadVehicleId(L, "getVehiclePanelState", id, model)) return Fail(L);
    if (!ReadByteArg(L, "getVehiclePanelState", 2, panel)) return Fail(L);
    (void)model;
    lua_pushnumber(L, panel < 7 ? CopyFlags(id).panels[panel] : 0);
    return 1;
}

int SetVehiclePanelState(lua_State* L) {
    uint32_t id = 0;
    unsigned char panel = 0;
    unsigned char state = 0;
    if (!ReadElement(L, "setVehiclePanelState", id)) return Fail(L);
    if (!ReadByteArg(L, "setVehiclePanelState", 2, panel)) return Fail(L);
    if (!ReadByteArg(L, "setVehiclePanelState", 3, state)) return Fail(L);
    if (lua_type(L, 4) != LUA_TNONE && lua_type(L, 4) != LUA_TNIL && lua_type(L, 4) != LUA_TBOOLEAN) {
        LogTypeError(L, "setVehiclePanelState", "bool", 4);
        return Fail(L);
    }
    if (lua_type(L, 5) != LUA_TNONE && lua_type(L, 5) != LUA_TNIL && lua_type(L, 5) != LUA_TBOOLEAN) {
        LogTypeError(L, "setVehiclePanelState", "bool", 5);
        return Fail(L);
    }
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0 || panel >= 7) return Fail(L);
    if (!WorldNative::SetVehiclePanelState(id, panel, state)) NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.panels[panel] = state;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleWheelStates(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleWheelStates", id, model)) return Fail(L);
    (void)model;
    const auto flags = CopyFlags(id);
    lua_pushnumber(L, flags.wheels[0]);
    lua_pushnumber(L, flags.wheels[1]);
    lua_pushnumber(L, flags.wheels[2]);
    lua_pushnumber(L, flags.wheels[3]);
    return 4;
}

int SetVehicleWheelStates(lua_State* L) {
    uint32_t id = 0;
    int frontLeft = -1;
    int rearLeft = -1;
    int frontRight = -1;
    int rearRight = -1;
    if (!ReadElement(L, "setVehicleWheelStates", id)) return Fail(L);
    if (!ReadOptionalSigned(L, "setVehicleWheelStates", 2, -1, frontLeft)) return Fail(L);
    if (!ReadOptionalSigned(L, "setVehicleWheelStates", 3, -1, rearLeft)) return Fail(L);
    if (!ReadOptionalSigned(L, "setVehicleWheelStates", 4, -1, frontRight)) return Fail(L);
    if (!ReadOptionalSigned(L, "setVehicleWheelStates", 5, -1, rearRight)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    auto flags = CopyFlags(id);
    unsigned char next[4] = {flags.wheels[0], flags.wheels[1], flags.wheels[2], flags.wheels[3]};
    const int values[4] = {frontLeft, rearLeft, frontRight, rearRight};
    for (int i = 0; i < 4; ++i) {
        if (values[i] >= 0 && values[i] <= 3) next[i] = static_cast<unsigned char>(values[i]);
    }
    if (next[0] == flags.wheels[0] && next[1] == flags.wheels[1] && next[2] == flags.wheels[2] && next[3] == flags.wheels[3]) return Fail(L);
    for (int i = 0; i < 4; ++i) {
        if (next[i] != flags.wheels[i]) {
            if (!WorldNative::SetVehicleWheelState(id, static_cast<uint8_t>(i), next[i]) &&
                (next[i] == 1 || next[i] == 2)) {
                WorldNative::BurstVehicleTyre(id, static_cast<uint8_t>(i));
            }
        }
    }
    flags.wheels[0] = next[0];
    flags.wheels[1] = next[1];
    flags.wheels[2] = next[2];
    flags.wheels[3] = next[3];
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int IsVehicleWheelOnGround(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    int wheel = 0;
    if (!ReadVehicleId(L, "isVehicleWheelOnGround", id, model)) return Fail(L);
    if (WheelIndex(L, "isVehicleWheelOnGround", wheel) != 0) return 1;
    (void)id;
    (void)model;
    (void)wheel;
    static bool noted = false;
    if (!noted) {
        noted = true;
        LUA_LOGI("DIAG isVehicleWheelOnGround: CVehicle::IsWheelCollided is not read");
    }
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleWheelFrictionState(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "getVehicleWheelFrictionState", "vehicle", 1).c_str());
    int wheel = 0;
    if (WheelIndex(L, "getVehicleWheelFrictionState", wheel) != 0) return luaL_error(L, "%s", ParserError(L, "getVehicleWheelFrictionState", "wheel-position", 2).c_str());
    (void)wheel;
    lua_pushnumber(L, 0);
    return 1;
}

int IsVehicleOnGround(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "isVehicleOnGround", id, model)) return Fail(L);
    (void)model;
    lua_pushboolean(L, Game::IsTrafficVehicleOnGround(id));
    return 1;
}

int IsVehicleOnAllWheels(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "isVehicleOnAllWheels", id, model)) return Fail(L);
    uint8_t contactWheels = 0;
    if (WorldNative::GetVehicleContactWheels(id, contactWheels)) {
        const char* vtype = VehicleTypeOf(model);
        if (std::strcmp(vtype, "Boat") == 0 || std::strcmp(vtype, "Helicopter") == 0) {
            lua_pushboolean(L, 0);
            return 1;
        }
        uint8_t required = 4u;
        if (std::strcmp(vtype, "Bike") == 0 || std::strcmp(vtype, "BMX") == 0) {
            required = 2u;
        } else if (std::strcmp(vtype, "Plane") == 0) {
            required = 3u;
        } else if (std::strcmp(vtype, "Trailer") == 0 &&
                   (model == 606 || model == 607 || model == 610 || model == 611)) {
            required = 2u;
        }
        lua_pushboolean(L, contactWheels >= required ? 1 : 0);
        return 1;
    }
    static bool noted = false;
    if (!noted) {
        noted = true;
        LUA_LOGI("DIAG isVehicleOnAllWheels: CVehicle::IsOnAllWheels is not read");
    }
    lua_pushboolean(L, 0);
    return 1;
}

int FixVehicle(lua_State* L) {
    uint32_t id = 0;
    if (!ReadElement(L, "fixVehicle", id)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    if (!WorldNative::FixVehicle(id)) NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    const int model = ServerWorld::ModelOf(id);
    flags.damageReady = false;
    for (unsigned char& door : flags.doors) door = 0;
    PrepareDamage(flags, model);
    for (unsigned char& wheel : flags.wheels) wheel = 0;
    for (unsigned char& panel : flags.panels) panel = 0;
    for (unsigned char& light : flags.lights) light = 0;
    flags.blown = false;
    UpdateFlags(id, flags);
    ServerWorld::NoteVehiclePose(id, false, nullptr, false, nullptr, true, 1000.f);
    NoteClientElementHealth(id, 1000.f);
    Game::RpcFixVehicle(id);
    lua_pushboolean(L, 1);
    return 1;
}

int IsVehicleBlown(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "isVehicleBlown", id, model)) return Fail(L);
    (void)model;
    lua_pushboolean(L, CopyFlags(id).blown ? 1 : 0);
    return 1;
}

int BlowVehicle(lua_State* L) {
    uint32_t id = 0;
    if (!ReadElement(L, "blowVehicle", id)) return Fail(L);
    if (lua_type(L, 2) != LUA_TNONE && lua_type(L, 2) != LUA_TNIL && lua_type(L, 2) != LUA_TBOOLEAN) {
        LogTypeError(L, "blowVehicle", "bool", 2);
        return Fail(L);
    }
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    const bool withExplosion = lua_type(L, 2) == LUA_TBOOLEAN ? (lua_toboolean(L, 2) != 0) : true;
    auto flags = CopyFlags(id);
    flags.blown = true;
    UpdateFlags(id, flags);
    ServerWorld::NoteVehiclePose(id, false, nullptr, false, nullptr, true, 0.f);
    NoteClientElementHealth(id, 0.f);
    WorldNative::BlowVehicle(id, withExplosion);
    Game::RpcBlowVehicle(id, withExplosion);
    lua_pushboolean(L, 1);
    return 1;
}

int AreVehicleLightsOn(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "areVehicleLightsOn", "vehicle", 1).c_str());
    lua_pushboolean(L, CopyFlags(ElementIdOf(L, 1)).overrideLights == 2 ? 1 : 0);
    return 1;
}

int GetVehicleCurrentGear(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleCurrentGear", id, model)) return Fail(L);
    (void)id;
    (void)model;
    lua_pushnumber(L, 0);
    return 1;
}

int GetVehicleTurnVelocity(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleTurnVelocity", id, model)) return Fail(L);
    (void)model;
    const auto flags = CopyFlags(id);
    lua_pushnumber(L, flags.turnX);
    lua_pushnumber(L, flags.turnY);
    lua_pushnumber(L, flags.turnZ);
    return 3;
}

int SetVehicleTurnVelocity(lua_State* L) {
    uint32_t id = 0;
    double x = 0;
    double y = 0;
    double z = 0;
    if (!ReadElement(L, "setVehicleTurnVelocity", id)) return Fail(L);
    if (!ReadFinite(L, "setVehicleTurnVelocity", 2, x)) return Fail(L);
    if (!ReadFinite(L, "setVehicleTurnVelocity", 3, y)) return Fail(L);
    if (!ReadFinite(L, "setVehicleTurnVelocity", 4, z)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.turnX = static_cast<float>(x);
    flags.turnY = static_cast<float>(y);
    flags.turnZ = static_cast<float>(z);
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleGravity(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleGravity", id, model)) return Fail(L);
    (void)model;
    const auto flags = CopyFlags(id);
    lua_pushnumber(L, flags.gravityX);
    lua_pushnumber(L, flags.gravityY);
    lua_pushnumber(L, flags.gravityZ);
    return 3;
}

int SetVehicleGravity(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    double x = 0;
    double y = 0;
    double z = 0;
    if (!ReadVehicleId(L, "setVehicleGravity", id, model)) return Fail(L);
    if (!ReadFinite(L, "setVehicleGravity", 2, x)) return Fail(L);
    if (!ReadFinite(L, "setVehicleGravity", 3, y)) return Fail(L);
    if (!ReadFinite(L, "setVehicleGravity", 4, z)) return Fail(L);
    (void)model;
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.gravityX = static_cast<float>(x);
    flags.gravityY = static_cast<float>(y);
    flags.gravityZ = static_cast<float>(z);
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleHeadLightColor(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleHeadLightColor", id, model)) return Fail(L);
    (void)model;
    const auto flags = CopyFlags(id);
    lua_pushnumber(L, flags.headR);
    lua_pushnumber(L, flags.headG);
    lua_pushnumber(L, flags.headB);
    return 3;
}

int SetVehicleHeadLightColor(lua_State* L) {
    uint32_t id = 0;
    unsigned char r = 0;
    unsigned char g = 0;
    unsigned char b = 0;
    if (!ReadElement(L, "setVehicleHeadLightColor", id)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleHeadLightColor", 2, r)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleHeadLightColor", 3, g)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleHeadLightColor", 4, b)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.headR = r;
    flags.headG = g;
    flags.headB = b;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetHelicopterRotorSpeed(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getHelicopterRotorSpeed", id, model)) return Fail(L);
    if (!IsHeliModel(model)) return Fail(L);
    lua_pushnumber(L, CopyFlags(id).heliRotor);
    return 1;
}

int TrainGetBool(lua_State* L, const char* function, bool VehicleFlags::*field) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, function, id, model)) return Fail(L);
    if (!IsTrainModel(model)) return Fail(L);
    lua_pushboolean(L, CopyFlags(id).*field ? 1 : 0);
    return 1;
}

int TrainSetBool(lua_State* L, const char* function, bool VehicleFlags::*field) {
    int model = 0;
    uint32_t id = 0;
    bool value = false;
    if (!ReadVehicleId(L, function, id, model)) return Fail(L);
    if (!ReadBoolArg(L, function, 2, value)) return Fail(L);
    if (!IsTrainModel(model)) return Fail(L);
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.*field = value;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int IsTrainDerailed(lua_State* L) { return TrainGetBool(L, "isTrainDerailed", &VehicleFlags::derailed); }
int SetTrainDerailed(lua_State* L) { return TrainSetBool(L, "setTrainDerailed", &VehicleFlags::derailed); }
int IsTrainDerailable(lua_State* L) { return TrainGetBool(L, "isTrainDerailable", &VehicleFlags::derailable); }
int SetTrainDerailable(lua_State* L) { return TrainSetBool(L, "setTrainDerailable", &VehicleFlags::derailable); }
int GetTrainDirection(lua_State* L) { return TrainGetBool(L, "getTrainDirection", &VehicleFlags::trainDirection); }
int SetTrainDirection(lua_State* L) { return TrainSetBool(L, "setTrainDirection", &VehicleFlags::trainDirection); }
int IsTrainChainEngine(lua_State* L) { return TrainGetBool(L, "isTrainChainEngine", &VehicleFlags::chainEngine); }

int GetTrainSpeed(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getTrainSpeed", id, model)) return Fail(L);
    if (!IsTrainModel(model)) return Fail(L);
    lua_pushnumber(L, CopyFlags(id).trainSpeed);
    return 1;
}

int SetTrainSpeed(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    double speed = 0;
    if (!ReadVehicleId(L, "setTrainSpeed", id, model)) return Fail(L);
    if (!ReadFinite(L, "setTrainSpeed", 2, speed)) return Fail(L);
    if (!IsTrainModel(model)) return Fail(L);
    WorldNative::SetTrainSpeed(id, static_cast<float>(speed));
    auto flags = CopyFlags(id);
    flags.trainSpeed = static_cast<float>(speed);
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetTrainTrack(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getTrainTrack", id, model)) return Fail(L);
    if (!IsTrainModel(model)) return Fail(L);
    const auto flags = CopyFlags(id);
    if (flags.derailed) return Fail(L);
    lua_pushinteger(L, flags.trainTrack);
    return 1;
}

int SetTrainTrack(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    double rawTrack = 0;
    if (!ReadVehicleId(L, "setTrainTrack", id, model)) return Fail(L);
    if (!ReadFinite(L, "setTrainTrack", 2, rawTrack)) return Fail(L);
    if (rawTrack < 0.0 || rawTrack > 3.0) {
        return luaL_error(L, "Invalid track number range (0-3)");
    }
    if (!IsTrainModel(model)) return Fail(L);
    auto flags = CopyFlags(id);
    if (flags.derailed) return Fail(L);
    NoteNativeVehicleGap();
    flags.trainTrack = static_cast<uint8_t>(rawTrack);
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetTrainPosition(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getTrainPosition", id, model)) return Fail(L);
    if (!IsTrainModel(model)) return Fail(L);
    const auto flags = CopyFlags(id);
    if (flags.derailed) return Fail(L);
    lua_pushnumber(L, flags.trainPosition);
    return 1;
}

int SetTrainPosition(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    double position = 0;
    if (!ReadVehicleId(L, "setTrainPosition", id, model)) return Fail(L);
    if (!ReadFinite(L, "setTrainPosition", 2, position)) return Fail(L);
    if (std::fabs(position) > static_cast<double>(std::numeric_limits<long>::max())) {
        LogFull("setTrainPosition", "Bad argument", "Train position supplied is too large");
        return Fail(L);
    }
    if (!IsTrainModel(model)) return Fail(L);
    auto flags = CopyFlags(id);
    if (flags.derailed) return Fail(L);
    NoteNativeVehicleGap();
    flags.trainPosition = static_cast<float>(position);
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleColor(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleColor", id, model)) return Fail(L);
    (void)model;
    bool rgb = false;
    if (lua_type(L, 2) == LUA_TBOOLEAN) rgb = lua_toboolean(L, 2) != 0;
    ServerWorld::ActorSpawn vehicle;
    if (!ServerWorld::CopyVisual(id, vehicle)) return Fail(L);
    const auto colors = vehicle.vehicleColors.value_or(VehicleColors{});
    if (rgb) {
        for (const auto& slot : colors.rgb)
            for (auto component : slot) lua_pushnumber(L, component);
        return 12;
    }
    for (size_t i = 0; i < colors.rgb.size(); ++i)
        lua_pushnumber(L, colors.palette ? (*colors.palette)[i] : ClosestVehiclePalette(colors.rgb[i]));
    return 4;
}

int SetVehicleColor(lua_State* L) {
    uint32_t id = 0;
    if (!ReadElement(L, "setVehicleColor", id)) return Fail(L);
    unsigned char values[12] = {};
    int count = 0;
    for (; count < 12; ++count) {
        if (!lua_isnumber(L, count + 2)) break;
        double number = 0;
        if (!ReadFinite(L, "setVehicleColor", count + 2, number)) return Fail(L);
        if (number < -static_cast<double>(FLT_EPSILON)) {
            LogFull("setVehicleColor", "Bad argument", "Expected positive value, got negative");
            return Fail(L);
        }
        values[count] = static_cast<unsigned char>(static_cast<int64_t>(number));
    }
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    if (count != 4 && count != 3 && count != 6 && count != 9 && count != 12) {
        LogFull("setVehicleColor", "Bad usage", "Incorrect number of color arguments");
        return Fail(L);
    }
    VehicleColors colors;
    if (count == 4) {
        colors.palette.emplace();
        for (unsigned i = 0; i < colors.rgb.size(); ++i) {
            (*colors.palette)[i] = values[i];
            if (values[i] < std::size(kVehiclePalette)) colors.rgb[i] = kVehiclePalette[values[i]];
        }
    } else {
        for (int i = 0; i < count; ++i) colors.rgb[i / 3][i % 3] = values[i];
    }
    if (!ServerWorld::SetVehicleColors(id, colors)) return Fail(L);
    const uint8_t p0 = colors.palette ? (*colors.palette)[0] : ClosestVehiclePalette(colors.rgb[0]);
    const uint8_t p1 = colors.palette ? (*colors.palette)[1] : ClosestVehiclePalette(colors.rgb[1]);
    const uint8_t p2 = colors.palette ? (*colors.palette)[2] : ClosestVehiclePalette(colors.rgb[2]);
    const uint8_t p3 = colors.palette ? (*colors.palette)[3] : ClosestVehiclePalette(colors.rgb[3]);
    WorldNative::SetVehicleColor(id, p0, p1, p2, p3);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleVariant(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleVariant", id, model)) return Fail(L);
    (void)model;
    const auto flags = CopyFlags(id);
    lua_pushnumber(L, flags.variant);
    lua_pushnumber(L, flags.variant2);
    return 2;
}

int SetVehicleVariant(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleVariant", "vehicle", 1).c_str());
    auto read = [&](int index, unsigned char fallback, unsigned char& out) {
        if (lua_type(L, index) == LUA_TNONE || lua_type(L, index) == LUA_TNIL) {
            out = fallback;
            return true;
        }
        if (!lua_isnumber(L, index)) return false;
        const lua_Number number = lua_tonumber(L, index);
        if (std::isnan(number) || number < 0 || number > 255) return false;
        out = static_cast<unsigned char>(number);
        return true;
    };
    unsigned char first = 254;
    unsigned char second = 254;
    if (!read(2, 254, first) || !read(3, 254, second))
        return luaL_error(L, "%s", ParserError(L, "setVehicleVariant", "number", 2).c_str());
    if (first == 254 && second == 254) {
        LUA_LOGI("DIAG setVehicleVariant: GetRandomVariation is not hooked");
        lua_pushboolean(L, 0);
        return 1;
    }
    if (!((first <= 5 || first == 255) && (second <= 5 || second == 255))) {
        lua_pushboolean(L, 0);
        return 1;
    }
    NoteNativeVehicleGap();
    auto flags = CopyFlags(ElementIdOf(L, 1));
    flags.variant = first;
    flags.variant2 = second;
    UpdateFlags(ElementIdOf(L, 1), flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleWheelScale(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "getVehicleWheelScale", "vehicle", 1).c_str());
    lua_pushnumber(L, CopyFlags(ElementIdOf(L, 1)).wheelScale);
    return 1;
}

int SetVehicleWheelScale(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleWheelScale", "vehicle", 1).c_str());
    if (!lua_isnumber(L, 2) || std::isnan(lua_tonumber(L, 2)))
        return luaL_error(L, "%s", ParserError(L, "setVehicleWheelScale", "number", 2).c_str());
    NoteNativeVehicleGap();
    auto flags = CopyFlags(ElementIdOf(L, 1));
    flags.wheelScale = static_cast<float>(lua_tonumber(L, 2));
    UpdateFlags(ElementIdOf(L, 1), flags);
    lua_pushboolean(L, 1);
    return 1;
}

int IsVehicleSmokeTrailEnabled(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "isVehicleSmokeTrailEnabled", "vehicle", 1).c_str());
    lua_pushboolean(L, CopyFlags(ElementIdOf(L, 1)).smokeTrail ? 1 : 0);
    return 1;
}

int SetVehicleSmokeTrailEnabled(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleSmokeTrailEnabled", "vehicle", 1).c_str());
    if (lua_type(L, 2) != LUA_TBOOLEAN)
        return luaL_error(L, "%s", ParserError(L, "setVehicleSmokeTrailEnabled", "boolean", 2).c_str());
    const int smokeModel = ServerWorld::ModelOf(ElementIdOf(L, 1));
    if (smokeModel != 512 && smokeModel != 513) return luaL_error(L, "Invalid model ID");
    NoteNativeVehicleGap();
    auto flags = CopyFlags(ElementIdOf(L, 1));
    flags.smokeTrail = lua_toboolean(L, 2) != 0;
    UpdateFlags(ElementIdOf(L, 1), flags);
    lua_pushboolean(L, 1);
    return 1;
}

// HandlingProperty enum values 1..33 (Shared/sdk/enums/HandlingProperty.h:14-52).
uint8_t HandlingPropertyFromName(const char* name) {
    static const char* const kNames[] = {
        "mass", "turnMass", "dragCoeff", "centerOfMass", "percentSubmerged", "tractionMultiplier", "driveType", "engineType",
        "numberOfGears", "engineAcceleration", "engineInertia", "maxVelocity", "brakeDeceleration", "brakeBias", "ABS",
        "steeringLock", "tractionLoss", "tractionBias", "suspensionForceLevel", "suspensionDamping", "suspensionHighSpeedDamping",
        "suspensionUpperLimit", "suspensionLowerLimit", "suspensionFrontRearBias", "suspensionAntiDiveMultiplier",
        "collisionDamageMultiplier", "seatOffsetDistance", "monetary", "handlingFlags", "modelFlags", "headLight", "tailLight", "animGroup",
    };
    if (!name) return 0;
    for (uint8_t i = 0; i < 33; ++i) {
        if (std::strcmp(kNames[i], name) == 0) return static_cast<uint8_t>(i + 1);
    }
    return 0;
}

bool SupportsSuspensionHandling(int model) {
    if (model <= 0) return true;
    const char* type = VehicleTypeOf(model);
    return std::strcmp(type, "Automobile") == 0 || std::strcmp(type, "Monster Truck") == 0;
}

const char* DriveTypeName(uint8_t code) {
    if (code == 'F') return "fwd";
    if (code == 'R') return "rwd";
    if (code == '4') return "awd";
    return nullptr;
}

const char* EngineTypeName(uint8_t code) {
    if (code == 'P') return "petrol";
    if (code == 'D') return "diesel";
    if (code == 'E') return "electric";
    return nullptr;
}

const char* LightTypeName(uint8_t code) {
    if (code == 0) return "long";
    if (code == 1) return "small";
    if (code == 2) return "big";
    return nullptr;
}

// CHandlingRPCs::SetVehicleHandling (CHandlingRPCs.cpp:41-77).
void ApplyHandlingSync(Entity::VehicleHandlingSync& dst, const Entity::VehicleHandlingSync& src, bool readSuspension) {
    dst.mass = src.mass;
    dst.turnMass = src.turnMass;
    dst.dragCoeff = src.dragCoeff;
    dst.centerOfMassX = src.centerOfMassX;
    dst.centerOfMassY = src.centerOfMassY;
    dst.centerOfMassZ = src.centerOfMassZ;
    dst.percentSubmerged = src.percentSubmerged;
    dst.tractionMultiplier = src.tractionMultiplier;
    dst.driveType = src.driveType;
    dst.engineType = src.engineType;
    dst.numberOfGears = src.numberOfGears;
    dst.engineAcceleration = src.engineAcceleration;
    dst.engineInertia = src.engineInertia;
    dst.maxVelocity = src.maxVelocity;
    dst.brakeDeceleration = src.brakeDeceleration;
    dst.brakeBias = src.brakeBias;
    dst.abs = src.abs;
    dst.steeringLock = src.steeringLock;
    dst.tractionLoss = src.tractionLoss;
    dst.tractionBias = src.tractionBias;
    if (readSuspension) {
        dst.suspensionForceLevel = src.suspensionForceLevel;
        dst.suspensionDamping = src.suspensionDamping;
        dst.suspensionHighSpeedDamping = src.suspensionHighSpeedDamping;
        dst.suspensionUpperLimit = src.suspensionUpperLimit;
        dst.suspensionLowerLimit = src.suspensionLowerLimit;
        dst.suspensionFrontRearBias = src.suspensionFrontRearBias;
        dst.suspensionAntiDiveMultiplier = src.suspensionAntiDiveMultiplier;
    }
    dst.collisionDamageMultiplier = src.collisionDamageMultiplier;
    dst.modelFlags = src.modelFlags;
    dst.handlingFlags = src.handlingFlags;
    dst.seatOffsetDistance = src.seatOffsetDistance;
}

bool ApplyHandlingFloatProp(Entity::VehicleHandlingSync& h, uint8_t prop, float v, bool readSuspension) {
    switch (prop) {
        case 1: h.mass = v; return true;
        case 2: h.turnMass = v; return true;
        case 3: h.dragCoeff = v; return true;
        case 6: h.tractionMultiplier = v; return true;
        case 10: h.engineAcceleration = v; return true;
        case 11: h.engineInertia = v; return true;
        case 12: h.maxVelocity = v; return true;
        case 13: h.brakeDeceleration = v; return true;
        case 14: h.brakeBias = v; return true;
        case 15: h.abs = (v != 0.f); return true;
        case 16: h.steeringLock = v; return true;
        case 17: h.tractionLoss = v; return true;
        case 18: h.tractionBias = v; return true;
        case 19: if (readSuspension) h.suspensionForceLevel = v; return true;
        case 20: if (readSuspension) h.suspensionDamping = v; return true;
        case 21: if (readSuspension) h.suspensionHighSpeedDamping = v; return true;
        case 22:
            if (readSuspension && v >= -50.f && v <= 50.f && v > h.suspensionLowerLimit + 0.01f &&
                (v >= 0.0001f || v <= -0.0001f)) {
                h.suspensionUpperLimit = v;
            }
            return true;
        case 23:
            if (readSuspension && v >= -50.f && v <= 50.f && v < h.suspensionUpperLimit - 0.01f &&
                (v >= 0.0001f || v <= -0.0001f)) {
                h.suspensionLowerLimit = v;
            }
            return true;
        case 24: if (readSuspension) h.suspensionFrontRearBias = v; return true;
        case 25: if (readSuspension) h.suspensionAntiDiveMultiplier = v; return true;
        case 26: h.collisionDamageMultiplier = v; return true;
        case 27: h.seatOffsetDistance = v; return true;
        default: return false;
    }
}

bool ResetHandlingProp(Entity::VehicleHandlingSync& h, const Entity::VehicleHandlingSync& orig, uint8_t prop) {
    switch (prop) {
        case 1: h.mass = orig.mass; return true;
        case 2: h.turnMass = orig.turnMass; return true;
        case 3: h.dragCoeff = orig.dragCoeff; return true;
        case 4:
            h.centerOfMassX = orig.centerOfMassX;
            h.centerOfMassY = orig.centerOfMassY;
            h.centerOfMassZ = orig.centerOfMassZ;
            return true;
        case 5: h.percentSubmerged = orig.percentSubmerged; return true;
        case 6: h.tractionMultiplier = orig.tractionMultiplier; return true;
        case 7: h.driveType = orig.driveType; return true;
        case 8: h.engineType = orig.engineType; return true;
        case 9: h.numberOfGears = orig.numberOfGears; return true;
        case 10: h.engineAcceleration = orig.engineAcceleration; return true;
        case 11: h.engineInertia = orig.engineInertia; return true;
        case 12: h.maxVelocity = orig.maxVelocity; return true;
        case 13: h.brakeDeceleration = orig.brakeDeceleration; return true;
        case 14: h.brakeBias = orig.brakeBias; return true;
        case 15: h.abs = orig.abs; return true;
        case 16: h.steeringLock = orig.steeringLock; return true;
        case 17: h.tractionLoss = orig.tractionLoss; return true;
        case 18: h.tractionBias = orig.tractionBias; return true;
        case 19: h.suspensionForceLevel = orig.suspensionForceLevel; return true;
        case 20: h.suspensionDamping = orig.suspensionDamping; return true;
        case 21: h.suspensionHighSpeedDamping = orig.suspensionHighSpeedDamping; return true;
        case 22: h.suspensionUpperLimit = orig.suspensionUpperLimit; return true;
        case 23: h.suspensionLowerLimit = orig.suspensionLowerLimit; return true;
        case 24: h.suspensionFrontRearBias = orig.suspensionFrontRearBias; return true;
        case 25: h.suspensionAntiDiveMultiplier = orig.suspensionAntiDiveMultiplier; return true;
        case 26: h.collisionDamageMultiplier = orig.collisionDamageMultiplier; return true;
        case 27: h.seatOffsetDistance = orig.seatOffsetDistance; return true;
        case 29: h.handlingFlags = orig.handlingFlags; return true;
        case 30: h.modelFlags = orig.modelFlags; return true;
        case 33: h.animGroup = orig.animGroup; return true;
        default: return false;
    }
}

void PushHandlingCenterOfMass(lua_State* L, const Entity::VehicleHandlingSync& h) {
    lua_createtable(L, 3, 0);
    lua_pushnumber(L, 1);
    lua_pushnumber(L, h.centerOfMassX);
    lua_settable(L, -3);
    lua_pushnumber(L, 2);
    lua_pushnumber(L, h.centerOfMassY);
    lua_settable(L, -3);
    lua_pushnumber(L, 3);
    lua_pushnumber(L, h.centerOfMassZ);
    lua_settable(L, -3);
}

bool KnownAudio(const char* name) {
    static const char* names[] = {
        "door-sound", "engine-off-soundbank-id", "engine-on-soundbank-id", "horn-high", "horn-ton", "horn-volume-delta",
        "radio-num", "radio-type", "sound-type", "bass-setting", "bass-eq", "field-c", "engine-upgrade", "vehicle-type-for-audio",
    };
    for (const char* item : names) if (std::strcmp(item, name) == 0) return true;
    return false;
}

bool KnownDummy(const char* name) {
    static const char* names[] = {
        "light_front_main", "light_rear_main", "light_front_second", "light_rear_second", "seat_front", "seat_rear",
        "exhaust", "engine", "gas_cap", "trailer_attach", "hand_rest", "exhaust_second", "wing_airtrail", "veh_gun",
    };
    for (const char* item : names) if (std::strcmp(item, name) == 0) return true;
    return false;
}

void NoteMissingModelData(const char* function) {
    static bool noted = false;
    if (noted) return;
    noted = true;
    LUA_LOGI("DIAG %s: CModelInfo and the handling/audio tables are not loaded", function);
}

int AddVehicleSirens(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "addVehicleSirens", "vehicle", 1).c_str());
    auto readCount = [&](int index, unsigned char& out) {
        if (!lua_isnumber(L, index) || std::isnan(lua_tonumber(L, index)))
            return luaL_error(L, "%s", ParserError(L, "addVehicleSirens", "number", index).c_str());
        const lua_Number number = lua_tonumber(L, index);
        if (number < 0.0 || number > 255.0)
            return luaL_error(L, "%s", ParserError(L, "addVehicleSirens", "number within the destination type range", index).c_str());
        out = static_cast<unsigned char>(number);
        return 0;
    };
    auto readFlag = [&](int index, bool fallback, bool& out) {
        const int type = lua_type(L, index);
        if (type == LUA_TNONE || type == LUA_TNIL) {
            out = fallback;
            return 0;
        }
        if (type != LUA_TBOOLEAN)
            return luaL_error(L, "%s", ParserError(L, "addVehicleSirens", "boolean", index).c_str());
        out = lua_toboolean(L, index) != 0;
        return 0;
    };
    unsigned char type = 0;
    unsigned char count = 0;
    bool flag360 = false;
    bool flagLos = true;
    bool flagRandom = true;
    bool flagSilent = false;
    if (readCount(2, type) != 0 || readCount(3, count) != 0) return 1;
    if (readFlag(4, false, flag360) != 0 || readFlag(5, true, flagLos) != 0 || readFlag(6, true, flagRandom) != 0 ||
        readFlag(7, false, flagSilent) != 0)
        return 1;
    if (type < 1 || type > 6 || count > 8) {
        lua_pushboolean(L, 0);
        return 1;
    }
    NoteNativeVehicleGap();
    auto flags = CopyFlags(ElementIdOf(L, 1));
    flags.sirenType = type;
    flags.sirenCount = count;
    flags.siren360 = flag360;
    flags.sirenLos = flagLos;
    flags.sirenRandom = flagRandom;
    flags.sirenSilent = flagSilent;
    UpdateFlags(ElementIdOf(L, 1), flags);
    lua_pushboolean(L, 1);
    return 1;
}

int RemoveVehicleSirens(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "removeVehicleSirens", "vehicle", 1).c_str());
    auto flags = CopyFlags(ElementIdOf(L, 1));
    flags.sirenCount = 0;
    flags.sirenType = 0;
    UpdateFlags(ElementIdOf(L, 1), flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleSirenParams(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleSirenParams", id, model)) return Fail(L);
    (void)model;
    const auto flags = CopyFlags(id);
    lua_newtable(L);
    lua_pushnumber(L, flags.sirenCount);
    lua_setfield(L, -2, "SirenCount");
    lua_pushnumber(L, flags.sirenType);
    lua_setfield(L, -2, "SirenType");
    lua_newtable(L);
    lua_pushboolean(L, flags.siren360 ? 1 : 0);
    lua_setfield(L, -2, "360");
    lua_pushboolean(L, flags.sirenLos ? 1 : 0);
    lua_setfield(L, -2, "DoLOSCheck");
    lua_pushboolean(L, flags.sirenRandom ? 1 : 0);
    lua_setfield(L, -2, "UseRandomiser");
    lua_pushboolean(L, flags.sirenSilent ? 1 : 0);
    lua_setfield(L, -2, "Silent");
    lua_setfield(L, -2, "Flags");
    return 1;
}

int GetVehicleSirens(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleSirens", id, model)) return Fail(L);
    (void)model;
    const auto flags = CopyFlags(id);
    lua_newtable(L);
    for (unsigned i = 0; i < flags.sirenCount && i < 8; ++i) {
        lua_pushinteger(L, static_cast<int>(i + 1));
        lua_newtable(L);
        lua_pushnumber(L, flags.sirenPoints[i].minAlpha);
        lua_setfield(L, -2, "Min_Alpha");
        lua_pushnumber(L, flags.sirenPoints[i].r);
        lua_setfield(L, -2, "Red");
        lua_pushnumber(L, flags.sirenPoints[i].g);
        lua_setfield(L, -2, "Green");
        lua_pushnumber(L, flags.sirenPoints[i].b);
        lua_setfield(L, -2, "Blue");
        lua_pushnumber(L, flags.sirenPoints[i].a);
        lua_setfield(L, -2, "Alpha");
        lua_pushnumber(L, flags.sirenPoints[i].x);
        lua_setfield(L, -2, "x");
        lua_pushnumber(L, flags.sirenPoints[i].y);
        lua_setfield(L, -2, "y");
        lua_pushnumber(L, flags.sirenPoints[i].z);
        lua_setfield(L, -2, "z");
        lua_settable(L, -3);
    }
    return 1;
}

int SetVehicleSirens(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    unsigned char siren = 0;
    if (!ReadVehicleId(L, "setVehicleSirens", id, model)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleSirens", 2, siren)) return Fail(L);
    (void)model;
    if (siren < 1 || siren > 8) return Fail(L);
    double x = 0;
    double y = 0;
    double z = 0;
    unsigned char r = 0;
    unsigned char g = 0;
    unsigned char b = 0;
    unsigned char a = 255;
    unsigned char minAlpha = 0;
    if (!ReadFinite(L, "setVehicleSirens", 3, x) || !ReadFinite(L, "setVehicleSirens", 4, y) || !ReadFinite(L, "setVehicleSirens", 5, z)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleSirens", 6, r) || !ReadByteArg(L, "setVehicleSirens", 7, g) || !ReadByteArg(L, "setVehicleSirens", 8, b)) return Fail(L);
    if (lua_type(L, 9) != LUA_TNONE && lua_type(L, 9) != LUA_TNIL && !ReadByteArg(L, "setVehicleSirens", 9, a)) return Fail(L);
    if (lua_type(L, 10) != LUA_TNONE && lua_type(L, 10) != LUA_TNIL && !ReadByteArg(L, "setVehicleSirens", 10, minAlpha)) return Fail(L);
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    auto& point = flags.sirenPoints[siren - 1];
    point.x = static_cast<float>(x);
    point.y = static_cast<float>(y);
    point.z = static_cast<float>(z);
    point.r = r;
    point.g = g;
    point.b = b;
    point.a = a;
    point.minAlpha = minAlpha;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleRotorState(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "getVehicleRotorState", "vehicle", 1).c_str());
    lua_pushboolean(L, CopyFlags(ElementIdOf(L, 1)).rotorState ? 1 : 0);
    return 1;
}

int SetVehicleRotorState(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleRotorState", "vehicle", 1).c_str());
    if (lua_type(L, 2) != LUA_TBOOLEAN) return luaL_error(L, "%s", ParserError(L, "setVehicleRotorState", "boolean", 2).c_str());
    const int model = ServerWorld::ModelOf(ElementIdOf(L, 1));
    if (!IsHeliModel(model) && !IsPlaneModel(model)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    NoteNativeVehicleGap();
    auto flags = CopyFlags(ElementIdOf(L, 1));
    flags.rotorState = lua_toboolean(L, 2) != 0;
    UpdateFlags(ElementIdOf(L, 1), flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetOriginalHandling(lua_State* L) {
    uint32_t supplied = 0;
    if (!ReadModelArg(L, "getOriginalHandling", supplied)) return Fail(L);
    uint16_t runtime = 0;
    if (!ResolveStockModel(supplied, runtime)) {
        LogFull("getOriginalHandling", "Bad usage", "invalid model ID");
        return Fail(L);
    }
    if (!IsStandardModel(runtime)) return Fail(L);
    NoteMissingModelData("getOriginalHandling");
    lua_pushboolean(L, 0);
    return 1;
}

// CLuaVehicleDefs::GetVehicleHandling (CLuaVehicleDefs.cpp:2919-3140).
int GetVehicleHandling(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleHandling", id, model)) return Fail(L);
    (void)model;
    const Entity::VehicleHandlingSync h = CopyFlags(id).handling;
    if (lua_type(L, 2) == LUA_TSTRING) {
        const uint8_t prop = HandlingPropertyFromName(lua_tostring(L, 2));
        switch (prop) {
            case 1: lua_pushnumber(L, h.mass); return 1;
            case 2: lua_pushnumber(L, h.turnMass); return 1;
            case 3: lua_pushnumber(L, h.dragCoeff); return 1;
            case 4: PushHandlingCenterOfMass(L, h); return 1;
            case 5: lua_pushnumber(L, h.percentSubmerged); return 1;
            case 6: lua_pushnumber(L, h.tractionMultiplier); return 1;
            case 7:
                if (const char* s = DriveTypeName(h.driveType)) lua_pushstring(L, s);
                else lua_pushstring(L, "");
                return 1;
            case 8:
                if (const char* s = EngineTypeName(h.engineType)) lua_pushstring(L, s);
                else lua_pushstring(L, "");
                return 1;
            case 9: lua_pushnumber(L, h.numberOfGears); return 1;
            case 10: lua_pushnumber(L, h.engineAcceleration); return 1;
            case 11: lua_pushnumber(L, h.engineInertia); return 1;
            case 12: lua_pushnumber(L, h.maxVelocity); return 1;
            case 13: lua_pushnumber(L, h.brakeDeceleration); return 1;
            case 14: lua_pushnumber(L, h.brakeBias); return 1;
            case 15: lua_pushnumber(L, h.abs ? 1.0 : 0.0); return 1;
            case 16: lua_pushnumber(L, h.steeringLock); return 1;
            case 17: lua_pushnumber(L, h.tractionLoss); return 1;
            case 18: lua_pushnumber(L, h.tractionBias); return 1;
            case 19: lua_pushnumber(L, h.suspensionForceLevel); return 1;
            case 20: lua_pushnumber(L, h.suspensionDamping); return 1;
            case 21: lua_pushnumber(L, h.suspensionHighSpeedDamping); return 1;
            case 22: lua_pushnumber(L, h.suspensionUpperLimit); return 1;
            case 23: lua_pushnumber(L, h.suspensionLowerLimit); return 1;
            case 24: lua_pushnumber(L, h.suspensionFrontRearBias); return 1;
            case 25: lua_pushnumber(L, h.suspensionAntiDiveMultiplier); return 1;
            case 26: lua_pushnumber(L, h.collisionDamageMultiplier); return 1;
            case 27: lua_pushnumber(L, h.seatOffsetDistance); return 1;
            case 28: lua_pushnumber(L, h.monetary); return 1;
            case 29: lua_pushnumber(L, h.handlingFlags); return 1;
            case 30: lua_pushnumber(L, h.modelFlags); return 1;
            case 31:
                if (const char* s = LightTypeName(h.headLight)) lua_pushstring(L, s);
                else lua_pushstring(L, "");
                return 1;
            case 32:
                if (const char* s = LightTypeName(h.tailLight)) lua_pushstring(L, s);
                else lua_pushstring(L, "");
                return 1;
            case 33: lua_pushnumber(L, h.animGroup); return 1;
            default:
                LogFull("getVehicleHandling", "Bad usage", "Invalid property");
                return Fail(L);
        }
    }

    lua_newtable(L);
    auto setNum = [&](const char* k, double v) { lua_pushnumber(L, v); lua_setfield(L, -2, k); };
    setNum("mass", h.mass);
    setNum("turnMass", h.turnMass);
    setNum("dragCoeff", h.dragCoeff);
    PushHandlingCenterOfMass(L, h);
    lua_setfield(L, -2, "centerOfMass");
    setNum("percentSubmerged", h.percentSubmerged);
    setNum("tractionMultiplier", h.tractionMultiplier);
    if (const char* s = DriveTypeName(h.driveType)) lua_pushstring(L, s); else lua_pushnil(L);
    lua_setfield(L, -2, "driveType");
    if (const char* s = EngineTypeName(h.engineType)) lua_pushstring(L, s); else lua_pushnil(L);
    lua_setfield(L, -2, "engineType");
    setNum("numberOfGears", h.numberOfGears);
    setNum("engineAcceleration", h.engineAcceleration);
    setNum("engineInertia", h.engineInertia);
    setNum("maxVelocity", h.maxVelocity);
    setNum("brakeDeceleration", h.brakeDeceleration);
    setNum("brakeBias", h.brakeBias);
    lua_pushboolean(L, h.abs ? 1 : 0);
    lua_setfield(L, -2, "ABS");
    setNum("steeringLock", h.steeringLock);
    setNum("tractionLoss", h.tractionLoss);
    setNum("tractionBias", h.tractionBias);
    setNum("suspensionForceLevel", h.suspensionForceLevel);
    setNum("suspensionDamping", h.suspensionDamping);
    setNum("suspensionHighSpeedDamping", h.suspensionHighSpeedDamping);
    setNum("suspensionUpperLimit", h.suspensionUpperLimit);
    setNum("suspensionLowerLimit", h.suspensionLowerLimit);
    setNum("suspensionFrontRearBias", h.suspensionFrontRearBias);
    setNum("suspensionAntiDiveMultiplier", h.suspensionAntiDiveMultiplier);
    setNum("collisionDamageMultiplier", h.collisionDamageMultiplier);
    setNum("seatOffsetDistance", h.seatOffsetDistance);
    setNum("handlingFlags", h.handlingFlags);
    setNum("modelFlags", h.modelFlags);
    setNum("monetary", h.monetary);
    if (const char* s = LightTypeName(h.headLight)) lua_pushstring(L, s); else lua_pushnil(L);
    lua_setfield(L, -2, "headLight");
    if (const char* s = LightTypeName(h.tailLight)) lua_pushstring(L, s); else lua_pushnil(L);
    lua_setfield(L, -2, "tailLight");
    setNum("animGroup", h.animGroup);
    return 1;
}

// CLuaVehicleDefs::SetVehicleHandling (CLuaVehicleDefs.cpp:2750-2916).
int SetVehicleHandling(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "setVehicleHandling", id, model)) return Fail(L);

    if (lua_isnoneornil(L, 2)) {
        NoteNativeVehicleGap();
        auto flags = CopyFlags(id);
        flags.handling = flags.originalHandling;
        UpdateFlags(id, flags);
        lua_pushboolean(L, 1);
        return 1;
    }

    if (lua_type(L, 2) != LUA_TSTRING) return Fail(L);
    const uint8_t prop = HandlingPropertyFromName(lua_tostring(L, 2));
    if (prop == 0) return Fail(L);

    auto flags = CopyFlags(id);
    if (lua_isnoneornil(L, 3)) {
        if (!ResetHandlingProp(flags.handling, flags.originalHandling, prop)) return Fail(L);
        NoteNativeVehicleGap();
        UpdateFlags(id, flags);
        lua_pushboolean(L, 1);
        return 1;
    }

    const bool readSuspension = SupportsSuspensionHandling(model);
    switch (prop) {
        case 1: case 2: case 3: case 6: case 10: case 11: case 12: case 13: case 14:
        case 16: case 17: case 18: case 19: case 20: case 21: case 22: case 23:
        case 24: case 25: case 26: case 27: {
            double v = 0.0;
            if (!ReadFinite(L, "setVehicleHandling", 3, v)) return Fail(L);
            if (!ApplyHandlingFloatProp(flags.handling, prop, static_cast<float>(v), readSuspension)) return Fail(L);
            break;
        }
        case 5:
        case 29:
        case 30: {
            double v = 0.0;
            if (!ReadFinite(L, "setVehicleHandling", 3, v) || v < 0.0) return Fail(L);
            const uint32_t u = static_cast<uint32_t>(v);
            if (prop == 5) flags.handling.percentSubmerged = u;
            else if (prop == 29) flags.handling.handlingFlags = u;
            else flags.handling.modelFlags = u;
            break;
        }
        case 9:
        case 33: {
            unsigned char u = 0;
            if (!ReadByteArg(L, "setVehicleHandling", 3, u)) return Fail(L);
            if (prop == 9) flags.handling.numberOfGears = u;
            else flags.handling.animGroup = u;
            break;
        }
        case 4: {
            if (!lua_istable(L, 3)) return Fail(L);
            lua_pushnumber(L, 1); lua_gettable(L, 3);
            const float x = static_cast<float>(lua_tonumber(L, -1)); lua_pop(L, 1);
            lua_pushnumber(L, 2); lua_gettable(L, 3);
            const float y = static_cast<float>(lua_tonumber(L, -1)); lua_pop(L, 1);
            lua_pushnumber(L, 3); lua_gettable(L, 3);
            const float z = static_cast<float>(lua_tonumber(L, -1)); lua_pop(L, 1);
            if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return Fail(L);
            flags.handling.centerOfMassX = x;
            flags.handling.centerOfMassY = y;
            flags.handling.centerOfMassZ = z;
            break;
        }
        case 7: {
            if (lua_type(L, 3) != LUA_TSTRING) return Fail(L);
            const char* s = lua_tostring(L, 3);
            if (!s) return Fail(L);
            if (std::strcmp(s, "fwd") == 0) flags.handling.driveType = 'F';
            else if (std::strcmp(s, "rwd") == 0) flags.handling.driveType = 'R';
            else if (std::strcmp(s, "awd") == 0) flags.handling.driveType = '4';
            else return Fail(L);
            break;
        }
        case 8: {
            if (lua_type(L, 3) != LUA_TSTRING) return Fail(L);
            const char* s = lua_tostring(L, 3);
            if (!s) return Fail(L);
            if (std::strcmp(s, "petrol") == 0) flags.handling.engineType = 'P';
            else if (std::strcmp(s, "diesel") == 0) flags.handling.engineType = 'D';
            else if (std::strcmp(s, "electric") == 0) flags.handling.engineType = 'E';
            else return Fail(L);
            break;
        }
        case 15: {
            bool b = false;
            if (!ReadBoolArg(L, "setVehicleHandling", 3, b)) return Fail(L);
            flags.handling.abs = b;
            break;
        }
        default:
            return Fail(L);
    }
    NoteNativeVehicleGap();
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleModelAudioSettings(lua_State* L) {
    if (!lua_isnumber(L, 1)) return luaL_error(L, "%s", ParserError(L, "getVehicleModelAudioSettings", "number", 1).c_str());
    const lua_Number number = lua_tonumber(L, 1);
    if (std::isnan(number) || number < 0 || number > 65534) return luaL_error(L, "Invalid model id");
    uint16_t runtime = 0;
    if (!ResolveStockModel(static_cast<uint32_t>(number), runtime) || !IsStandardModel(runtime)) return luaL_error(L, "Invalid model id");
    NoteMissingModelData("getVehicleModelAudioSettings");
    lua_pushboolean(L, 0);
    return 1;
}

int GetVehicleAudioSettings(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "getVehicleAudioSettings", "vehicle", 1).c_str());
    NoteMissingModelData("getVehicleAudioSettings");
    lua_pushboolean(L, 0);
    return 1;
}

int SetVehicleModelAudioSetting(lua_State* L) {
    if (!lua_isnumber(L, 1)) return luaL_error(L, "%s", ParserError(L, "setVehicleModelAudioSetting", "number", 1).c_str());
    const int model = static_cast<int>(lua_tonumber(L, 1));
    if (!IsStandardModel(model)) return luaL_error(L, "Cannot change audio setting for allocated vechiles");
    const char* property = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
    if (!property || !KnownAudio(property)) return luaL_error(L, "%s", ParserError(L, "setVehicleModelAudioSetting", "vehicle-audio-setting", 2).c_str());
    if (!lua_isnumber(L, 3) || std::isnan(lua_tonumber(L, 3)))
        return luaL_error(L, "%s", ParserError(L, "setVehicleModelAudioSetting", "number", 3).c_str());
    NoteMissingModelData("setVehicleModelAudioSetting");
    lua_pushboolean(L, 0);
    return 1;
}

int SetVehicleAudioSetting(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleAudioSetting", "vehicle", 1).c_str());
    const char* property = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
    if (!property || !KnownAudio(property)) return luaL_error(L, "%s", ParserError(L, "setVehicleAudioSetting", "vehicle-audio-setting", 2).c_str());
    if (!lua_isnumber(L, 3) || std::isnan(lua_tonumber(L, 3)))
        return luaL_error(L, "%s", ParserError(L, "setVehicleAudioSetting", "number", 3).c_str());
    NoteMissingModelData("setVehicleAudioSetting");
    lua_pushboolean(L, 0);
    return 1;
}

int ResetVehicleAudioSettings(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "resetVehicleAudioSettings", "vehicle", 1).c_str());
    NoteMissingModelData("resetVehicleAudioSettings");
    lua_pushboolean(L, 0);
    return 1;
}

int ResetVehicleModelAudioSettings(lua_State* L) {
    if (!lua_isnumber(L, 1) || !IsStandardModel(static_cast<int>(lua_tonumber(L, 1))))
        return luaL_error(L, "Cannot change audio setting for allocated vechiles");
    NoteMissingModelData("resetVehicleModelAudioSettings");
    lua_pushboolean(L, 0);
    return 1;
}

int ModelDataMiss(lua_State* L, const char* function) {
    uint32_t supplied = 0;
    if (!ReadModelArg(L, function, supplied)) return Fail(L);
    uint16_t runtime = 0;
    if (!ResolveStockModel(supplied, runtime)) {
        LogFull(function, "Bad usage", "invalid model ID");
        return Fail(L);
    }
    const char* dummy = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
    if (!dummy || !KnownDummy(dummy)) {
        LogTypeError(L, function, "vehicle-dummy", 2);
        return Fail(L);
    }
    NoteMissingModelData(function);
    (void)runtime;
    lua_pushboolean(L, 0);
    return 1;
}

int GetVehicleModelDummyPosition(lua_State* L) { return ModelDataMiss(L, "getVehicleModelDummyPosition"); }
int SetVehicleModelDummyPosition(lua_State* L) { return ModelDataMiss(L, "setVehicleModelDummyPosition"); }

int GetVehicleModelDummyDefaultPosition(lua_State* L) {
    if (!lua_isnumber(L, 1)) return luaL_error(L, "%s", ParserError(L, "getVehicleModelDummyDefaultPosition", "number", 1).c_str());
    const char* dummy = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
    if (!dummy || !KnownDummy(dummy)) return luaL_error(L, "%s", ParserError(L, "getVehicleModelDummyDefaultPosition", "vehicle-dummy", 2).c_str());
    NoteMissingModelData("getVehicleModelDummyDefaultPosition");
    lua_pushboolean(L, 0);
    return 1;
}

int GetVehicleDummyPosition(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "getVehicleDummyPosition", "vehicle", 1).c_str());
    const char* dummy = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
    if (!dummy || !KnownDummy(dummy)) return luaL_error(L, "%s", ParserError(L, "getVehicleDummyPosition", "vehicle-dummy", 2).c_str());
    NoteMissingModelData("getVehicleDummyPosition");
    lua_pushboolean(L, 0);
    return 1;
}

int SetVehicleDummyPosition(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleDummyPosition", "vehicle", 1).c_str());
    const char* dummy = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
    if (!dummy || !KnownDummy(dummy)) return luaL_error(L, "%s", ParserError(L, "setVehicleDummyPosition", "vehicle-dummy", 2).c_str());
    NoteMissingModelData("setVehicleDummyPosition");
    lua_pushboolean(L, 0);
    return 1;
}

int ResetVehicleDummyPositions(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "resetVehicleDummyPositions", "vehicle", 1).c_str());
    NoteMissingModelData("resetVehicleDummyPositions");
    lua_pushboolean(L, 0);
    return 1;
}

int GetVehicleModelExhaustFumesPosition(lua_State* L) {
    uint32_t supplied = 0;
    if (!ReadModelArg(L, "getVehicleModelExhaustFumesPosition", supplied)) return Fail(L);
    uint16_t runtime = 0;
    if (!ResolveStockModel(supplied, runtime) || !IsStandardModel(runtime)) {
        LogFull("getVehicleModelExhaustFumesPosition", "Bad usage", "invalid model ID");
        return Fail(L);
    }
    NoteMissingModelData("getVehicleModelExhaustFumesPosition");
    lua_pushboolean(L, 0);
    return 1;
}

int SetVehicleModelExhaustFumesPosition(lua_State* L) {
    uint32_t supplied = 0;
    if (!ReadModelArg(L, "setVehicleModelExhaustFumesPosition", supplied)) return Fail(L);
    uint16_t runtime = 0;
    if (!ResolveStockModel(supplied, runtime) || !IsStandardModel(runtime)) {
        LogFull("setVehicleModelExhaustFumesPosition", "Bad usage", "invalid model ID");
        return Fail(L);
    }
    NoteMissingModelData("setVehicleModelExhaustFumesPosition");
    lua_pushboolean(L, 0);
    return 1;
}

int GetVehicleModelWheelSize(lua_State* L) {
    if (!lua_isnumber(L, 1)) return luaL_error(L, "%s", ParserError(L, "getVehicleModelWheelSize", "number", 1).c_str());
    if (lua_type(L, 2) == LUA_TSTRING) {
        const char* group = lua_tostring(L, 2);
        if (!group || (std::strcmp(group, "front_axle") != 0 && std::strcmp(group, "rear_axle") != 0 && std::strcmp(group, "all_wheels") != 0))
            return luaL_error(L, "%s", ParserError(L, "getVehicleModelWheelSize", "resizable-vehicle-wheel-group", 2).c_str());
    } else if (lua_type(L, 2) != LUA_TNONE && lua_type(L, 2) != LUA_TNIL) {
        return luaL_error(L, "%s", ParserError(L, "getVehicleModelWheelSize", "resizable-vehicle-wheel-group", 2).c_str());
    }
    return luaL_error(L, "Invalid model ID");
}

int SetVehicleModelWheelSize(lua_State* L) {
    if (!lua_isnumber(L, 1)) return luaL_error(L, "%s", ParserError(L, "setVehicleModelWheelSize", "number", 1).c_str());
    const char* group = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
    if (lua_type(L, 2) != LUA_TSTRING)
        return luaL_error(L, "%s", ParserError(L, "setVehicleModelWheelSize", "enum", 2).c_str());
    if (!group || (std::strcmp(group, "front_axle") != 0 && std::strcmp(group, "rear_axle") != 0 && std::strcmp(group, "all_wheels") != 0))
        return luaL_error(L, "%s", ParserError(L, "setVehicleModelWheelSize", "resizable-vehicle-wheel-group", 2).c_str());
    if (!lua_isnumber(L, 3) || std::isnan(lua_tonumber(L, 3)))
        return luaL_error(L, "%s", ParserError(L, "setVehicleModelWheelSize", "number", 3).c_str());
    if (!(lua_tonumber(L, 3) > 0.0)) return luaL_error(L, "Invalid wheel size");
    return luaL_error(L, "Invalid model ID");
}

int GetVehicleEntryPoints(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "getVehicleEntryPoints", "vehicle", 1).c_str());
    NoteMissingModelData("getVehicleEntryPoints");
    lua_pushboolean(L, 0);
    return 1;
}

int GetVehicleCompatibleUpgrades(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleCompatibleUpgrades", id, model)) return Fail(L);
    (void)id;
    (void)model;
    NoteMissingModelData("getVehicleCompatibleUpgrades");
    lua_pushboolean(L, 0);
    return 1;
}

int GetVehicleNativeAutoPilotDiagnostic(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleNativeAutoPilotDiagnostic", id, model)) return Fail(L);
    (void)id;
    (void)model;
    lua_pushboolean(L, 0);
    return 1;
}

int SpawnVehicleFlyingComponent(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "spawnVehicleFlyingComponent", "vehicle", 1).c_str());
    const uint32_t id = ElementIdOf(L, 1);
    if (!lua_isnumber(L, 2)) return luaL_error(L, "%s", ParserError(L, "spawnVehicleFlyingComponent", "number", 2).c_str());
    const int node = static_cast<int>(lua_tonumber(L, 2));
    if (node < 1 || node >= 25) return luaL_error(L, "Invalid component index");
    int collision = 2;  // Desktop default CAutomobile::SpawnFlyingComponent collisionType = 2
    if (lua_type(L, 3) != LUA_TNONE && lua_type(L, 3) != LUA_TNIL) {
        if (!lua_isnumber(L, 3)) return luaL_error(L, "%s", ParserError(L, "spawnVehicleFlyingComponent", "number", 3).c_str());
        collision = static_cast<int>(lua_tonumber(L, 3));
        if (collision < 0 || collision >= 6) return luaL_error(L, "Invalid collision type index");
    }
    lua_pushboolean(L, Game::RpcSpawnVehicleFlyingComponent(id, node, collision) ? 1 : 0);
    return 1;
}

int DefaultNitroCount(uint16_t upgrade) {
    if (upgrade == 1009) return 2;
    if (upgrade == 1008) return 5;
    if (upgrade == 1010) return 10;
    return 0;
}

int IsVehicleNitroRecharging(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "isVehicleNitroRecharging", id, model)) return Fail(L);
    (void)model;
    if (ServerWorld::VehicleNitroUpgrade(id) == 0) return Fail(L);
    const auto flags = CopyFlags(id);
    lua_pushboolean(L, (!flags.nitroActivated && flags.nitroLevel < 0.f) ? 1 : 0);
    return 1;
}

int IsVehicleNitroActivated(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "isVehicleNitroActivated", id, model)) return Fail(L);
    (void)model;
    if (ServerWorld::VehicleNitroUpgrade(id) == 0) return Fail(L);
    lua_pushboolean(L, CopyFlags(id).nitroActivated ? 1 : 0);
    return 1;
}

int GetVehicleNitroCount(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleNitroCount", id, model)) return Fail(L);
    (void)model;
    const uint16_t upgrade = ServerWorld::VehicleNitroUpgrade(id);
    if (upgrade == 0) return Fail(L);
    const auto flags = CopyFlags(id);
    lua_pushinteger(L, flags.nitroCount >= 0 ? flags.nitroCount : DefaultNitroCount(upgrade));
    return 1;
}

int GetVehicleNitroLevel(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleNitroLevel", id, model)) return Fail(L);
    (void)model;
    if (ServerWorld::VehicleNitroUpgrade(id) == 0) return Fail(L);
    lua_pushnumber(L, CopyFlags(id).nitroLevel);
    return 1;
}

int SetVehicleNitroActivated(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    bool value = false;
    if (!ReadVehicleId(L, "setVehicleNitroActivated", id, model)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleNitroActivated", 2, value)) return Fail(L);
    (void)model;
    auto flags = CopyFlags(id);
    flags.nitroActivated = value;
    UpdateFlags(id, flags);
    if (const uint16_t upgrade = ServerWorld::VehicleNitroUpgrade(id); upgrade != 0) {
        const int count = flags.nitroCount >= 0 ? flags.nitroCount : DefaultNitroCount(upgrade);
        WorldNative::SetVehicleNitroState(id, count, flags.nitroLevel);
    }
    lua_pushboolean(L, value ? 1 : 0);
    ActiveVmFireElementEvent(L, "onClientVehicleNitroStateChange", id, 1);
    lua_pushboolean(L, 1);
    return 1;
}

int SetVehicleNitroCount(lua_State* L) {
    uint32_t id = 0;
    unsigned char count = 0;
    if (!ReadElement(L, "setVehicleNitroCount", id)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleNitroCount", 2, count)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0 || count > 100) return Fail(L);
    if (ServerWorld::VehicleNitroUpgrade(id) == 0) return Fail(L);
    auto flags = CopyFlags(id);
    flags.nitroCount = static_cast<int>(count);
    UpdateFlags(id, flags);
    WorldNative::SetVehicleNitroState(id, flags.nitroCount, flags.nitroLevel);
    lua_pushboolean(L, 1);
    return 1;
}

int SetVehicleNitroLevel(lua_State* L) {
    uint32_t id = 0;
    double level = 0;
    if (!ReadElement(L, "setVehicleNitroLevel", id)) return Fail(L);
    if (!ReadFinite(L, "setVehicleNitroLevel", 2, level)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    if (level < -1.0 || level > 1.0) return Fail(L);
    const uint16_t upgrade = ServerWorld::VehicleNitroUpgrade(id);
    if (upgrade == 0) return Fail(L);
    auto flags = CopyFlags(id);
    flags.nitroLevel = static_cast<float>(level);
    UpdateFlags(id, flags);
    const int count = flags.nitroCount >= 0 ? flags.nitroCount : DefaultNitroCount(upgrade);
    WorldNative::SetVehicleNitroState(id, count, flags.nitroLevel);
    lua_pushboolean(L, 1);
    return 1;
}

bool IsAdjustableModel(int model) {
    return HasModel(model, {520, 525, 524, 486, 406, 443, 531, 530, 592});
}

bool RadioUpgradeAllowed(int model) {
    const char* type = VehicleTypeOf(model);
    return std::strcmp(type, "Train") != 0 && std::strcmp(type, "Boat") != 0 && std::strcmp(type, "Bike") != 0 &&
           std::strcmp(type, "BMX") != 0 && std::strcmp(type, "Helicopter") != 0 && type[0] != '\0';
}

void PushElementId(lua_State* L, uint32_t id) {
    PushElement(L, id);
}

int GetVehicleAdjustableProperty(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleAdjustableProperty", id, model)) return Fail(L);
    if (!IsAdjustableModel(model)) return Fail(L);
    lua_pushnumber(L, CopyFlags(id).adjustable);
    return 1;
}

int SetVehicleAdjustableProperty(lua_State* L) {
    uint32_t id = 0;
    unsigned short value = 0;
    if (!ReadElement(L, "setVehicleAdjustableProperty", id)) return Fail(L);
    if (!ReadUnsignedShortArg(L, "setVehicleAdjustableProperty", 2, value)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.adjustable = value;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleTurretPosition(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleTurretPosition", id, model)) return Fail(L);
    (void)model;
    const auto flags = CopyFlags(id);
    lua_pushnumber(L, flags.turretH);
    lua_pushnumber(L, flags.turretV);
    return 2;
}

int SetVehicleTurretPosition(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    double horizontal = 0;
    double vertical = 0;
    if (!ReadVehicleId(L, "setVehicleTurretPosition", id, model)) return Fail(L);
    if (!ReadFinite(L, "setVehicleTurretPosition", 2, horizontal)) return Fail(L);
    if (!ReadFinite(L, "setVehicleTurretPosition", 3, vertical)) return Fail(L);
    (void)model;
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.turretH = static_cast<float>(horizontal);
    flags.turretV = static_cast<float>(vertical);
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleDoorOpenRatio(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    unsigned char door = 0;
    if (!ReadVehicleId(L, "getVehicleDoorOpenRatio", id, model)) return Fail(L);
    if (!ReadByteArg(L, "getVehicleDoorOpenRatio", 2, door)) return Fail(L);
    (void)model;
    if (door > 5) return Fail(L);
    lua_pushnumber(L, CopyFlags(id).doorRatio[door]);
    return 1;
}

int SetVehicleDoorOpenRatio(lua_State* L) {
    uint32_t id = 0;
    unsigned char door = 0;
    double ratio = 0;
    if (!ReadElement(L, "setVehicleDoorOpenRatio", id)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleDoorOpenRatio", 2, door)) return Fail(L);
    if (!ReadFinite(L, "setVehicleDoorOpenRatio", 3, ratio)) return Fail(L);
    if (lua_type(L, 4) != LUA_TNONE && lua_type(L, 4) != LUA_TNIL && !lua_isnumber(L, 4)) {
        LogTypeError(L, "setVehicleDoorOpenRatio", "number", 4);
        return Fail(L);
    }
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0 || door > 5) return Fail(L);
    WorldNative::SetVehicleDoorOpenRatio(id, door, static_cast<float>(ratio));
    auto flags = CopyFlags(id);
    flags.doorRatio[door] = static_cast<float>(ratio);
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetHeliBladeCollisionsEnabled(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getHeliBladeCollisionsEnabled", id, model)) return Fail(L);
    (void)model;
    if (!CopyFlags(id).heliBlades) return Fail(L);
    lua_pushboolean(L, 1);
    return 1;
}

int SetHeliBladeCollisionsEnabled(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    bool enabled = true;
    if (!ReadVehicleId(L, "setHeliBladeCollisionsEnabled", id, model)) return Fail(L);
    if (!ReadBoolArg(L, "setHeliBladeCollisionsEnabled", 2, enabled)) return Fail(L);
    (void)model;
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.heliBlades = enabled;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int SetHelicopterRotorSpeed(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    double speed = 0;
    if (!ReadVehicleId(L, "setHelicopterRotorSpeed", id, model)) return Fail(L);
    if (!ReadFinite(L, "setHelicopterRotorSpeed", 2, speed)) return Fail(L);
    if (!IsHeliModel(model)) return Fail(L);
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.heliRotor = static_cast<float>(speed);
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleRotorSpeed(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "getVehicleRotorSpeed", "vehicle", 1).c_str());
    const int model = ServerWorld::ModelOf(ElementIdOf(L, 1));
    const auto flags = CopyFlags(ElementIdOf(L, 1));
    if (IsHeliModel(model)) {
        lua_pushnumber(L, flags.heliRotor);
        return 1;
    }
    if (IsPlaneModel(model)) {
        lua_pushnumber(L, flags.planeRotor);
        return 1;
    }
    lua_pushboolean(L, 0);
    return 1;
}

int SetVehicleRotorSpeed(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleRotorSpeed", "vehicle", 1).c_str());
    if (!lua_isnumber(L, 2) || std::isnan(lua_tonumber(L, 2)))
        return luaL_error(L, "%s", ParserError(L, "setVehicleRotorSpeed", "number", 2).c_str());
    const int model = ServerWorld::ModelOf(ElementIdOf(L, 1));
    if (!IsHeliModel(model) && !IsPlaneModel(model)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    NoteNativeVehicleGap();
    auto flags = CopyFlags(ElementIdOf(L, 1));
    if (IsHeliModel(model)) flags.heliRotor = static_cast<float>(lua_tonumber(L, 2));
    else flags.planeRotor = static_cast<float>(lua_tonumber(L, 2));
    UpdateFlags(ElementIdOf(L, 1), flags);
    lua_pushboolean(L, 1);
    return 1;
}

int IsVehicleWindowOpen(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    unsigned char window = 0;
    if (!ReadVehicleId(L, "isVehicleWindowOpen", id, model)) return Fail(L);
    if (!ReadByteArg(L, "isVehicleWindowOpen", 2, window)) return Fail(L);
    (void)model;
    if (window < 7 && CopyFlags(id).windows[window]) {
        lua_pushboolean(L, 1);
        return 1;
    }
    return Fail(L);
}

int SetVehicleWindowOpen(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    unsigned char window = 0;
    bool open = false;
    if (!ReadVehicleId(L, "setVehicleWindowOpen", id, model)) return Fail(L);
    if (!ReadByteArg(L, "setVehicleWindowOpen", 2, window)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleWindowOpen", 3, open)) return Fail(L);
    (void)model;
    if (window >= 7) return Fail(L);
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.windows[window] = open;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int IsVehicleParkingBrakeEnabled(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "isVehicleParkingBrakeEnabled", "vehicle", 1).c_str());
    lua_pushboolean(L, CopyFlags(ElementIdOf(L, 1)).parkingBrake ? 1 : 0);
    return 1;
}

int SetVehicleParkingBrake(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleParkingBrake", "vehicle", 1).c_str());
    if (lua_type(L, 2) != LUA_TBOOLEAN)
        return luaL_error(L, "%s", ParserError(L, "setVehicleParkingBrake", "boolean", 2).c_str());
    NoteNativeVehicleGap();
    auto flags = CopyFlags(ElementIdOf(L, 1));
    flags.parkingBrake = lua_toboolean(L, 2) != 0;
    UpdateFlags(ElementIdOf(L, 1), flags);
    lua_pushboolean(L, 1);
    return 1;
}

int SetVehicleDoorsUndamageable(lua_State* L) {
    uint32_t id = 0;
    bool value = false;
    if (!ReadElement(L, "setVehicleDoorsUndamageable", id)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleDoorsUndamageable", 2, value)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    NoteNativeVehicleGap();
    auto flags = CopyFlags(id);
    flags.doorsUndamageable = value;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int SetVehicleLoadCollisionFlag(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleLoadCollisionFlag", "vehicle", 1).c_str());
    if (lua_type(L, 2) != LUA_TBOOLEAN)
        return luaL_error(L, "%s", ParserError(L, "setVehicleLoadCollisionFlag", "boolean", 2).c_str());
    Game::SetTrafficVehicleLoadCollision(ElementIdOf(L, 1), lua_toboolean(L, 2) != 0);
    auto flags = CopyFlags(ElementIdOf(L, 1));
    flags.loadCollision = lua_toboolean(L, 2) != 0;
    UpdateFlags(ElementIdOf(L, 1), flags);
    lua_pushboolean(L, 1);
    return 1;
}

int SetVehiclePhysicalProofs(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehiclePhysicalProofs", "vehicle", 1).c_str());
    for (int index = 2; index <= 6; ++index) {
        if (lua_type(L, index) != LUA_TBOOLEAN)
            return luaL_error(L, "%s", ParserError(L, "setVehiclePhysicalProofs", "boolean", index).c_str());
    }
    const uint32_t id = ElementIdOf(L, 1);
    const bool bullet = lua_toboolean(L, 2) != 0;
    const bool fire = lua_toboolean(L, 3) != 0;
    const bool explosion = lua_toboolean(L, 4) != 0;
    const bool collision = lua_toboolean(L, 5) != 0;
    const bool melee = lua_toboolean(L, 6) != 0;
    WorldNative::SetVehiclePhysicalProofs(id, bullet, fire, explosion, collision, melee);
    lua_pushboolean(L, 1);
    return 1;
}

int SetVehicleWheelsRotation(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleWheelsRotation", "vehicle", 1).c_str());
    if (!lua_isnumber(L, 2) || std::isnan(lua_tonumber(L, 2)))
        return luaL_error(L, "%s", ParserError(L, "setVehicleWheelsRotation", "number", 2).c_str());
    static bool noted = false;
    if (!noted) {
        noted = true;
        LUA_LOGI("DIAG setVehicleWheelsRotation: CVehicle::SetVehicleWheelRotation is not hooked");
    }
    lua_pushboolean(L, 0);
    return 1;
}

int GetVehicleStraightLineDistance(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "getVehicleStraightLineDistance", "vehicle", 1).c_str());
    lua_pushboolean(L, 0);
    return 1;
}

int SetVehicleStraightLineDistance(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehicleStraightLineDistance", "vehicle", 1).c_str());
    if (!lua_isnumber(L, 2) || std::isnan(lua_tonumber(L, 2)))
        return luaL_error(L, "%s", ParserError(L, "setVehicleStraightLineDistance", "number", 2).c_str());
    lua_pushboolean(L, 0);
    return 1;
}

int GetVehicleTowedByVehicle(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleTowedByVehicle", id, model)) return Fail(L);
    (void)model;
    const uint32_t towed = CopyFlags(id).towed;
    if (towed == 0) return Fail(L);
    PushElementId(L, towed);
    return 1;
}

int GetVehicleTowingVehicle(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleTowingVehicle", id, model)) return Fail(L);
    (void)model;
    const uint32_t tower = CopyFlags(id).towedBy;
    if (tower == 0) return Fail(L);
    PushElementId(L, tower);
    return 1;
}

int AttachTrailerToVehicle(lua_State* L) {
    int model = 0;
    uint32_t tower = 0;
    if (!ReadVehicleId(L, "attachTrailerToVehicle", tower, model)) return Fail(L);
    if (!IsElementArg(L, 2) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 2)), "vehicle") != 0) {
        LogTypeError(L, "attachTrailerToVehicle", "vehicle", 2);
        return Fail(L);
    }
    for (int index = 3; index <= 5; ++index) {
        if (lua_type(L, index) == LUA_TNONE || lua_type(L, index) == LUA_TNIL) continue;
        if (!lua_isnumber(L, index) || std::isnan(lua_tonumber(L, index))) {
            LogTypeError(L, "attachTrailerToVehicle", "number", index);
            return Fail(L);
        }
    }
    const uint32_t trailer = ElementIdOf(L, 2);
    if (trailer == tower) return Fail(L);
    auto towerFlags = CopyFlags(tower);
    auto trailerFlags = CopyFlags(trailer);
    if (towerFlags.towed != 0 || trailerFlags.towedBy != 0) return Fail(L);
    NoteNativeVehicleGap();
    towerFlags.towed = trailer;
    trailerFlags.towedBy = tower;
    if (IsTrainModel(model) && IsTrainModel(ServerWorld::ModelOf(trailer)) && trailerFlags.towed == 0) towerFlags.chainEngine = true;
    UpdateFlags(tower, towerFlags);
    UpdateFlags(trailer, trailerFlags);
    lua_pushboolean(L, 1);
    return 1;
}

int DetachTrailerFromVehicle(lua_State* L) {
    int model = 0;
    uint32_t tower = 0;
    if (!ReadVehicleId(L, "detachTrailerFromVehicle", tower, model)) return Fail(L);
    uint32_t requested = 0;
    if (lua_type(L, 2) != LUA_TNONE && lua_type(L, 2) != LUA_TNIL) {
        if (!IsElementArg(L, 2) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 2)), "vehicle") != 0) {
            LogTypeError(L, "detachTrailerFromVehicle", "vehicle", 2);
            return Fail(L);
        }
        requested = ElementIdOf(L, 2);
    }
    auto flags = CopyFlags(tower);
    if (flags.towed == 0 || (requested != 0 && flags.towed != requested)) return Fail(L);
    (void)model;
    auto trailer = CopyFlags(flags.towed);
    trailer.towedBy = 0;
    UpdateFlags(flags.towed, trailer);
    flags.towed = 0;
    UpdateFlags(tower, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleUpgradeOnSlot(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    unsigned char slot = 0;
    if (!ReadVehicleId(L, "getVehicleUpgradeOnSlot", id, model)) return Fail(L);
    if (!ReadByteArg(L, "getVehicleUpgradeOnSlot", 2, slot)) return Fail(L);
    (void)model;
    const auto flags = CopyFlags(id);
    lua_pushnumber(L, slot == 8 ? ServerWorld::VehicleNitroUpgrade(id) : slot < 17 ? flags.upgrades[slot] : 0);
    return 1;
}

int GetVehicleUpgrades(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleUpgrades", id, model)) return Fail(L);
    (void)model;
    auto flags = CopyFlags(id);
    flags.upgrades[8] = ServerWorld::VehicleNitroUpgrade(id);
    lua_newtable(L);
    int index = 1;
    for (unsigned short upgrade : flags.upgrades) {
        if (upgrade == 0) continue;
        lua_pushinteger(L, index++);
        lua_pushnumber(L, upgrade);
        lua_settable(L, -3);
    }
    return 1;
}

int AddVehicleUpgrade(lua_State* L) {
    uint32_t id = 0;
    if (!ReadElement(L, "addVehicleUpgrade", id)) return Fail(L);
    if (lua_type(L, 2) == LUA_TSTRING) {
        const char* text = lua_tostring(L, 2);
        if (!text || std::strcmp(text, "all") != 0) {
            LogTypeError(L, "addVehicleUpgrade", "number", 2);
            return Fail(L);
        }
        LUA_LOGI("DIAG addVehicleUpgrade: the full compatibility table is not loaded");
        lua_pushboolean(L, 0);
        return 1;
    }
    unsigned short upgrade = 0;
    if (!ReadUnsignedShortArg(L, "addVehicleUpgrade", 2, upgrade)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    if (Entity::VehicleModels::IsNitroUpgrade(upgrade)) {
        const bool ok = ServerWorld::SetVehicleNitroUpgrade(id, upgrade, true);
        if (ok) {
            auto flags = CopyFlags(id);
            flags.nitroCount = DefaultNitroCount(upgrade);
            flags.nitroLevel = 1.f;
            UpdateFlags(id, flags);
            WorldNative::SetVehicleUpgrade(id, upgrade, true);
            WorldNative::SetVehicleNitroState(id, flags.nitroCount, flags.nitroLevel);
        }
        lua_pushboolean(L, ok);
        return 1;
    }
    const int model = ServerWorld::ModelOf(id);
    if (upgrade < 1000 || upgrade > 1193 || !RadioUpgradeAllowed(model) || upgrade != 1086) {
        if (upgrade == 1086) return Fail(L);
        LUA_LOGI("DIAG addVehicleUpgrade: upgrade %u compatibility is not loaded", upgrade);
        lua_pushboolean(L, 0);
        return 1;
    }
    WorldNative::SetVehicleUpgrade(id, 1086, true);
    auto flags = CopyFlags(id);
    flags.upgrades[10] = 1086;
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

int RemoveVehicleUpgrade(lua_State* L) {
    uint32_t id = 0;
    unsigned short upgrade = 0;
    if (!ReadElement(L, "removeVehicleUpgrade", id)) return Fail(L);
    if (!ReadUnsignedShortArg(L, "removeVehicleUpgrade", 2, upgrade)) return Fail(L);
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    if (Entity::VehicleModels::IsNitroUpgrade(upgrade)) {
        const bool ok = ServerWorld::SetVehicleNitroUpgrade(id, upgrade, false);
        if (ok) {
            auto flags = CopyFlags(id);
            flags.nitroCount = -1;
            flags.nitroLevel = 1.f;
            flags.nitroActivated = false;
            UpdateFlags(id, flags);
            WorldNative::SetVehicleUpgrade(id, upgrade, false);
            WorldNative::SetVehicleNitroState(id, 0, 0.f);
        }
        lua_pushboolean(L, ok);
        return 1;
    }
    unsigned char slot = 0;
    if (!SlotFromUpgrade(upgrade, slot)) return Fail(L);
    auto flags = CopyFlags(id);
    if (flags.upgrades[slot] != upgrade) return Fail(L);
    flags.upgrades[slot] = 0;
    UpdateFlags(id, flags);
    WorldNative::SetVehicleUpgrade(id, upgrade, false);
    lua_pushboolean(L, 1);
    return 1;
}

int GetVehicleComponents(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    if (!ReadVehicleId(L, "getVehicleComponents", id, model)) return Fail(L);
    (void)id;
    (void)model;
    static bool noted = false;
    if (!noted) {
        noted = true;
        LUA_LOGI("DIAG getVehicleComponents: the vehicle clump component list is not loaded");
    }
    lua_newtable(L);
    return 1;
}

int ComponentMiss(lua_State* L, const char* function) {
    int model = 0;
    uint32_t id = 0;
    std::string name;
    if (!ReadVehicleId(L, function, id, model)) return Fail(L);
    if (!ReadScriptStringArg(L, function, 2, name)) return Fail(L);
    (void)id;
    (void)model;
    (void)name;
    lua_pushboolean(L, 0);
    return 1;
}

int GetVehicleComponentPosition(lua_State* L) { return ComponentMiss(L, "getVehicleComponentPosition"); }
int GetVehicleComponentRotation(lua_State* L) { return ComponentMiss(L, "getVehicleComponentRotation"); }
int GetVehicleComponentScale(lua_State* L) { return ComponentMiss(L, "getVehicleComponentScale"); }
int GetVehicleComponentVisible(lua_State* L) { return ComponentMiss(L, "getVehicleComponentVisible"); }
int ResetVehicleComponentPosition(lua_State* L) { return ComponentMiss(L, "resetVehicleComponentPosition"); }
int ResetVehicleComponentRotation(lua_State* L) { return ComponentMiss(L, "resetVehicleComponentRotation"); }
int ResetVehicleComponentScale(lua_State* L) { return ComponentMiss(L, "resetVehicleComponentScale"); }

int SetComponentVector(lua_State* L, const char* function, const char* defaultBase) {
    int model = 0;
    uint32_t id = 0;
    std::string name;
    if (!ReadVehicleId(L, function, id, model)) return Fail(L);
    if (!ReadScriptStringArg(L, function, 2, name)) return Fail(L);
    for (int index = 3; index <= 5; ++index) {
        if (!lua_isnumber(L, index) || std::isnan(lua_tonumber(L, index))) {
            LogTypeError(L, function, "number", index);
            return Fail(L);
        }
    }
    if (lua_type(L, 6) != LUA_TNONE && lua_type(L, 6) != LUA_TNIL) {
        const char* base = lua_type(L, 6) == LUA_TSTRING ? lua_tostring(L, 6) : nullptr;
        if (!base || (std::strcmp(base, "root") != 0 && std::strcmp(base, "parent") != 0)) {
            LogTypeError(L, function, "component-base", 6);
            return Fail(L);
        }
    }
    (void)id;
    (void)model;
    (void)name;
    (void)defaultBase;
    lua_pushboolean(L, 0);
    return 1;
}

int SetVehicleComponentPosition(lua_State* L) { return SetComponentVector(L, "setVehicleComponentPosition", "root"); }
int SetVehicleComponentRotation(lua_State* L) { return SetComponentVector(L, "setVehicleComponentRotation", "parent"); }
int SetVehicleComponentScale(lua_State* L) { return SetComponentVector(L, "setVehicleComponentScale", "parent"); }
int SetVehicleComponentVisible(lua_State* L) {
    int model = 0;
    uint32_t id = 0;
    std::string name;
    bool visible = false;
    if (!ReadVehicleId(L, "setVehicleComponentVisible", id, model)) return Fail(L);
    if (!ReadScriptStringArg(L, "setVehicleComponentVisible", 2, name)) return Fail(L);
    if (!ReadBoolArg(L, "setVehicleComponentVisible", 3, visible)) return Fail(L);
    (void)id;
    (void)model;
    (void)name;
    (void)visible;
    lua_pushboolean(L, 0);
    return 1;
}

int CreateVehicle(lua_State* L) {
    uint32_t model = 0;
    if (!ReadModelArg(L, "createVehicle", model)) return Fail(L);
    float pos[3] = {0.f, 0.f, 0.f};
    for (int index = 2; index <= 4; ++index) {
        if (!lua_isnumber(L, index) || std::isnan(lua_tonumber(L, index))) {
            LogTypeError(L, "createVehicle", "number", index);
            return Fail(L);
        }
        pos[index - 2] = static_cast<float>(lua_tonumber(L, index));
    }
    if (ActiveVmOwnerNet() == 0) return Fail(L);
    float rot[3] = {0.f, 0.f, 0.f};
    for (int index = 5; index <= 7; ++index) {
        if (lua_isnumber(L, index) && !std::isnan(lua_tonumber(L, index))) {
            rot[index - 5] = static_cast<float>(lua_tonumber(L, index));
        }
    }
    const uint32_t id = CreateResourceElement("vehicle");
    if (!id) return Fail(L);
    ServerWorld::NoteVehicle(id, static_cast<int>(model));
    ServerWorld::NoteVehiclePose(id, true, pos, true, rot, true, 1000.f);
    NoteClientElementHealth(id, 1000.f);
    if (lua_type(L, 8) == LUA_TSTRING) {
        size_t len = 0;
        const char* plate = lua_tolstring(L, 8, &len);
        if (plate && len > 0) {
            auto flags = CopyFlags(id);
            flags.plate.assign(plate, std::min<size_t>(len, 8));
            UpdateFlags(id, flags);
        }
    }
    PushElement(L, id);
    return 1;
}

int RequestVehicleRecording(lua_State* L) {
    if (!lua_isnumber(L, 1) || std::isnan(lua_tonumber(L, 1)))
        return luaL_error(L, "%s", ParserError(L, "requestVehicleRecording", "number", 1).c_str());
    if (ActiveVmOwnerNet() == 0) {
        lua_pushboolean(L, 0);
        return 1;
    }
    LUA_LOGI("DIAG requestVehicleRecording: CVehicleRecording is not hooked");
    lua_pushboolean(L, 0);
    return 1;
}

int LoadVehicleRecording(lua_State* L) {
    if (lua_type(L, 1) != LUA_TSTRING && lua_type(L, 1) != LUA_TNUMBER)
        return luaL_error(L, "%s", ParserError(L, "loadVehicleRecording", "string", 1).c_str());
    lua_pushboolean(L, 0);
    return 1;
}

int IsVehicleRecordingLoaded(lua_State* L) {
    if (!lua_isnumber(L, 1) || std::isnan(lua_tonumber(L, 1)))
        return luaL_error(L, "%s", ParserError(L, "isVehicleRecordingLoaded", "number", 1).c_str());
    lua_pushboolean(L, 0);
    return 1;
}

int IsVehiclePlaybackActive(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "isVehiclePlaybackActive", "vehicle", 1).c_str());
    lua_pushboolean(L, 0);
    return 1;
}

int StartVehiclePlayback(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "startVehiclePlayback", "vehicle", 1).c_str());
    if (!lua_isnumber(L, 2) || std::isnan(lua_tonumber(L, 2)))
        return luaL_error(L, "%s", ParserError(L, "startVehiclePlayback", "number", 2).c_str());
    lua_pushboolean(L, 0);
    return 1;
}

int StopVehiclePlayback(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "stopVehiclePlayback", "vehicle", 1).c_str());
    lua_pushboolean(L, 0);
    return 1;
}

int SetVehiclePlaybackSpeed(lua_State* L) {
    if (!IsElementArg(L, 1) || std::strcmp(ServerWorld::ElementKindName(ElementIdOf(L, 1)), "vehicle") != 0)
        return luaL_error(L, "%s", ParserError(L, "setVehiclePlaybackSpeed", "vehicle", 1).c_str());
    if (!lua_isnumber(L, 2) || std::isnan(lua_tonumber(L, 2)))
        return luaL_error(L, "%s", ParserError(L, "setVehiclePlaybackSpeed", "number", 2).c_str());
    lua_pushboolean(L, 0);
    return 1;
}

int SetVehicleDirtLevel(lua_State* L) {
    uint32_t id = 0;
    if (!ReadElement(L, "setVehicleDirtLevel", id)) return Fail(L);
    if (!lua_isnumber(L, 2)) {
        LogTypeError(L, "setVehicleDirtLevel", "number", 2);
        return Fail(L);
    }
    const lua_Number number = lua_tonumber(L, 2);
    if (std::isnan(number)) {
        LogFull("setVehicleDirtLevel", "Bad argument", "Expected number, got NaN");
        return Fail(L);
    }
    if (std::strcmp(ServerWorld::ElementKindName(id), "vehicle") != 0) return Fail(L);
    WorldNative::SetVehicleDirtLevel(id, static_cast<float>(number));
    auto flags = CopyFlags(id);
    flags.dirt = static_cast<float>(number);
    UpdateFlags(id, flags);
    lua_pushboolean(L, 1);
    return 1;
}

void Register(lua_State* L) {
    const struct {
        const char* name;
        lua_CFunction fn;
    } binds[] = {
        {"getVehicleController", GetVehicleController},
        {"getVehicleMaxPassengers", GetVehicleMaxPassengers},
        {"getVehicleOccupant", GetVehicleOccupant},
        {"getVehicleOccupants", GetVehicleOccupants},
        {"getVehicleModelFromName", GetVehicleModelFromName},
        // CLuaCompatibilityDefs.cpp:55.
        {"getVehicleIDFromName", GetVehicleModelFromName},
        {"getVehicleName", GetVehicleName},
        {"getVehicleNameFromModel", GetVehicleNameFromModel},
        // CLuaCompatibilityDefs.cpp:58.
        {"getVehicleNameFromID", GetVehicleNameFromModel},
        {"getVehicleType", GetVehicleType},
        {"getVehicleUpgradeSlotName", GetVehicleUpgradeSlotName},
        {"isVehicleLocked", IsVehicleLocked},
        {"setVehicleLocked", SetVehicleLocked},
        {"getVehicleDoorLockMode", GetVehicleDoorLockMode},
        {"setVehicleDoorLockMode", SetVehicleDoorLockMode},
        {"getVehicleEngineState", GetVehicleEngineState},
        {"setVehicleEngineState", SetVehicleEngineState},
        {"getVehicleOverrideLights", GetVehicleOverrideLights},
        {"setVehicleOverrideLights", SetVehicleOverrideLights},
        {"getVehiclePaintjob", GetVehiclePaintjob},
        {"setVehiclePaintjob", SetVehiclePaintjob},
        {"getVehiclePlateText", GetVehiclePlateText},
        {"setVehiclePlateText", SetVehiclePlateText},
        {"isVehicleDamageProof", IsVehicleDamageProof},
        {"setVehicleDamageProof", SetVehicleDamageProof},
        {"isVehicleFuelTankExplodable", IsVehicleFuelTankExplodable},
        {"setVehicleFuelTankExplodable", SetVehicleFuelTankExplodable},
        {"isVehicleFrozen", IsVehicleFrozen},
        {"setVehicleFrozen", SetVehicleFrozen},
        {"getVehicleLandingGearDown", GetVehicleLandingGearDown},
        {"setVehicleLandingGearDown", SetVehicleLandingGearDown},
        {"getVehicleSirensOn", GetVehicleSirensOn},
        {"setVehicleSirensOn", SetVehicleSirensOn},
        {"isVehicleTaxiLightOn", IsVehicleTaxiLightOn},
        {"setVehicleTaxiLightOn", SetVehicleTaxiLightOn},
        {"getVehicleTyresCanBurst", GetVehicleTyresCanBurst},
        {"setVehicleTyresCanBurst", SetVehicleTyresCanBurst},
        {"setVehicleDirtLevel", SetVehicleDirtLevel},
        {"getVehicleDoorState", GetVehicleDoorState},
        {"setVehicleDoorState", SetVehicleDoorState},
        {"getVehicleLightState", GetVehicleLightState},
        {"setVehicleLightState", SetVehicleLightState},
        {"getVehiclePanelState", GetVehiclePanelState},
        {"setVehiclePanelState", SetVehiclePanelState},
        {"getVehicleWheelStates", GetVehicleWheelStates},
        {"setVehicleWheelStates", SetVehicleWheelStates},
        {"isVehicleWheelOnGround", IsVehicleWheelOnGround},
        {"getVehicleWheelFrictionState", GetVehicleWheelFrictionState},
        {"isVehicleOnGround", IsVehicleOnGround},
        {"isVehicleOnAllWheels", IsVehicleOnAllWheels},
        {"fixVehicle", FixVehicle},
        {"isVehicleBlown", IsVehicleBlown},
        {"blowVehicle", BlowVehicle},
        {"areVehicleLightsOn", AreVehicleLightsOn},
        {"getVehicleCurrentGear", GetVehicleCurrentGear},
        {"getVehicleTurnVelocity", GetVehicleTurnVelocity},
        {"setVehicleTurnVelocity", SetVehicleTurnVelocity},
        {"getVehicleGravity", GetVehicleGravity},
        {"setVehicleGravity", SetVehicleGravity},
        {"getVehicleHeadLightColor", GetVehicleHeadLightColor},
        {"setVehicleHeadLightColor", SetVehicleHeadLightColor},
        {"getHelicopterRotorSpeed", GetHelicopterRotorSpeed},
        {"isTrainDerailed", IsTrainDerailed},
        {"setTrainDerailed", SetTrainDerailed},
        {"isTrainDerailable", IsTrainDerailable},
        {"setTrainDerailable", SetTrainDerailable},
        {"getTrainDirection", GetTrainDirection},
        {"setTrainDirection", SetTrainDirection},
        {"isTrainChainEngine", IsTrainChainEngine},
        {"getTrainSpeed", GetTrainSpeed},
        {"setTrainSpeed", SetTrainSpeed},
        {"getTrainTrack", GetTrainTrack},
        {"setTrainTrack", SetTrainTrack},
        {"getTrainPosition", GetTrainPosition},
        {"setTrainPosition", SetTrainPosition},
        {"getVehicleColor", GetVehicleColor},
        {"setVehicleColor", SetVehicleColor},
        {"getVehicleVariant", GetVehicleVariant},
        {"setVehicleVariant", SetVehicleVariant},
        {"getVehicleWheelScale", GetVehicleWheelScale},
        {"setVehicleWheelScale", SetVehicleWheelScale},
        {"isVehicleSmokeTrailEnabled", IsVehicleSmokeTrailEnabled},
        {"setVehicleSmokeTrailEnabled", SetVehicleSmokeTrailEnabled},
        {"isVehicleNitroRecharging", IsVehicleNitroRecharging},
        {"isVehicleNitroActivated", IsVehicleNitroActivated},
        {"getVehicleNitroCount", GetVehicleNitroCount},
        {"getVehicleNitroLevel", GetVehicleNitroLevel},
        {"setVehicleNitroActivated", SetVehicleNitroActivated},
        {"setVehicleNitroCount", SetVehicleNitroCount},
        {"setVehicleNitroLevel", SetVehicleNitroLevel},
        {"getVehicleAdjustableProperty", GetVehicleAdjustableProperty},
        {"setVehicleAdjustableProperty", SetVehicleAdjustableProperty},
        {"getVehicleTurretPosition", GetVehicleTurretPosition},
        {"setVehicleTurretPosition", SetVehicleTurretPosition},
        {"getVehicleDoorOpenRatio", GetVehicleDoorOpenRatio},
        {"setVehicleDoorOpenRatio", SetVehicleDoorOpenRatio},
        {"getHeliBladeCollisionsEnabled", GetHeliBladeCollisionsEnabled},
        {"setHeliBladeCollisionsEnabled", SetHeliBladeCollisionsEnabled},
        {"setHelicopterRotorSpeed", SetHelicopterRotorSpeed},
        {"getVehicleRotorSpeed", GetVehicleRotorSpeed},
        {"setVehicleRotorSpeed", SetVehicleRotorSpeed},
        {"isVehicleWindowOpen", IsVehicleWindowOpen},
        {"setVehicleWindowOpen", SetVehicleWindowOpen},
        {"isVehicleParkingBrakeEnabled", IsVehicleParkingBrakeEnabled},
        {"setVehicleParkingBrake", SetVehicleParkingBrake},
        {"setVehicleDoorsUndamageable", SetVehicleDoorsUndamageable},
        {"setVehicleLoadCollisionFlag", SetVehicleLoadCollisionFlag},
        {"setVehiclePhysicalProofs", SetVehiclePhysicalProofs},
        {"setVehicleWheelsRotation", SetVehicleWheelsRotation},
        {"getVehicleStraightLineDistance", GetVehicleStraightLineDistance},
        {"setVehicleStraightLineDistance", SetVehicleStraightLineDistance},
        {"getVehicleTowedByVehicle", GetVehicleTowedByVehicle},
        {"getVehicleTowingVehicle", GetVehicleTowingVehicle},
        {"attachTrailerToVehicle", AttachTrailerToVehicle},
        {"detachTrailerFromVehicle", DetachTrailerFromVehicle},
        {"getVehicleUpgradeOnSlot", GetVehicleUpgradeOnSlot},
        {"getVehicleUpgrades", GetVehicleUpgrades},
        {"addVehicleUpgrade", AddVehicleUpgrade},
        {"removeVehicleUpgrade", RemoveVehicleUpgrade},
        {"getVehicleComponents", GetVehicleComponents},
        {"getVehicleComponentPosition", GetVehicleComponentPosition},
        {"setVehicleComponentPosition", SetVehicleComponentPosition},
        {"getVehicleComponentRotation", GetVehicleComponentRotation},
        {"setVehicleComponentRotation", SetVehicleComponentRotation},
        {"getVehicleComponentScale", GetVehicleComponentScale},
        {"setVehicleComponentScale", SetVehicleComponentScale},
        {"getVehicleComponentVisible", GetVehicleComponentVisible},
        {"setVehicleComponentVisible", SetVehicleComponentVisible},
        {"resetVehicleComponentPosition", ResetVehicleComponentPosition},
        {"resetVehicleComponentRotation", ResetVehicleComponentRotation},
        {"resetVehicleComponentScale", ResetVehicleComponentScale},
        {"createVehicle", CreateVehicle},
        {"requestVehicleRecording", RequestVehicleRecording},
        {"loadVehicleRecording", LoadVehicleRecording},
        {"isVehicleRecordingLoaded", IsVehicleRecordingLoaded},
        {"isVehiclePlaybackActive", IsVehiclePlaybackActive},
        {"startVehiclePlayback", StartVehiclePlayback},
        {"stopVehiclePlayback", StopVehiclePlayback},
        {"setVehiclePlaybackSpeed", SetVehiclePlaybackSpeed},
        {"addVehicleSirens", AddVehicleSirens},
        {"removeVehicleSirens", RemoveVehicleSirens},
        {"getVehicleSirenParams", GetVehicleSirenParams},
        {"getVehicleSirens", GetVehicleSirens},
        {"setVehicleSirens", SetVehicleSirens},
        {"getVehicleRotorState", GetVehicleRotorState},
        {"setVehicleRotorState", SetVehicleRotorState},
        {"getOriginalHandling", GetOriginalHandling},
        {"getVehicleHandling", GetVehicleHandling},
        {"setVehicleHandling", SetVehicleHandling},
        {"getVehicleModelAudioSettings", GetVehicleModelAudioSettings},
        {"getVehicleAudioSettings", GetVehicleAudioSettings},
        {"setVehicleModelAudioSetting", SetVehicleModelAudioSetting},
        {"setVehicleAudioSetting", SetVehicleAudioSetting},
        {"resetVehicleAudioSettings", ResetVehicleAudioSettings},
        {"resetVehicleModelAudioSettings", ResetVehicleModelAudioSettings},
        {"getVehicleModelDummyPosition", GetVehicleModelDummyPosition},
        {"setVehicleModelDummyPosition", SetVehicleModelDummyPosition},
        {"getVehicleModelDummyDefaultPosition", GetVehicleModelDummyDefaultPosition},
        {"getVehicleDummyPosition", GetVehicleDummyPosition},
        {"setVehicleDummyPosition", SetVehicleDummyPosition},
        {"resetVehicleDummyPositions", ResetVehicleDummyPositions},
        {"getVehicleModelExhaustFumesPosition", GetVehicleModelExhaustFumesPosition},
        {"setVehicleModelExhaustFumesPosition", SetVehicleModelExhaustFumesPosition},
        {"getVehicleModelWheelSize", GetVehicleModelWheelSize},
        {"setVehicleModelWheelSize", SetVehicleModelWheelSize},
        {"getVehicleEntryPoints", GetVehicleEntryPoints},
        {"getVehicleCompatibleUpgrades", GetVehicleCompatibleUpgrades},
        {"getVehicleNativeAutoPilotDiagnostic", GetVehicleNativeAutoPilotDiagnostic},
        {"spawnVehicleFlyingComponent", SpawnVehicleFlyingComponent},
    };
    for (const auto& bind : binds) {
        lua_pushcfunction(L, bind.fn);
        lua_setglobal(L, bind.name);
    }
}

}  // namespace

void BindVehicleLua(lua_State* L) { Register(L); }

bool VehicleBodyFrozen(uint32_t id) { return VehicleFrozenOf(id); }

void NoteVehicleFrozenField(uint32_t id, bool frozen) {
    if (!id) return;
    auto flags = CopyFlags(id);
    flags.frozen = frozen;
    UpdateFlags(id, flags);
}

void VehicleApplyDamageSync(uint32_t id, const bool doorChanged[6], const uint8_t doors[6],
                            const bool wheelChanged[4], const uint8_t wheels[4],
                            const bool panelChanged[7], const uint8_t panels[7],
                            const bool lightChanged[4], const uint8_t lights[4]) {
    const int model = ServerWorld::ModelOf(id);
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& flags = g_vehicleFlags[id];
    PrepareDamage(flags, model);
    for (int i = 0; i < 6; ++i)
        if (doorChanged[i]) flags.doors[i] = doors[i];
    for (int i = 0; i < 4; ++i)
        if (wheelChanged[i]) flags.wheels[i] = wheels[i];
    for (int i = 0; i < 7; ++i)
        if (panelChanged[i]) flags.panels[i] = panels[i];
    for (int i = 0; i < 4; ++i)
        if (lightChanged[i]) flags.lights[i] = lights[i];
}

bool VehicleApplyDamageNative(uint32_t id, const bool doorChanged[6], const uint8_t doors[6],
                              const bool wheelChanged[4], const uint8_t wheels[4],
                              const bool panelChanged[7], const uint8_t panels[7],
                              const bool lightChanged[4], const uint8_t lights[4]) {
    bool anyChange = false;
    bool nativeOk = false;
    for (int i = 0; i < 6; ++i) {
        if (!doorChanged[i]) continue;
        anyChange = true;
        if (WorldNative::SetVehicleDoorState(id, static_cast<uint8_t>(i), doors[i])) nativeOk = true;
    }
    for (int i = 0; i < 4; ++i) {
        if (!wheelChanged[i]) continue;
        anyChange = true;
        if (WorldNative::SetVehicleWheelState(id, static_cast<uint8_t>(i), wheels[i])) nativeOk = true;
    }
    for (int i = 0; i < 7; ++i) {
        if (!panelChanged[i]) continue;
        anyChange = true;
        if (WorldNative::SetVehiclePanelState(id, static_cast<uint8_t>(i), panels[i])) nativeOk = true;
    }
    for (int i = 0; i < 4; ++i) {
        if (!lightChanged[i]) continue;
        anyChange = true;
        if (WorldNative::SetVehicleLightState(id, static_cast<uint8_t>(i), lights[i])) nativeOk = true;
    }
    return !anyChange || nativeOk;
}

void VehicleApplyFixState(uint32_t id, bool resetSpawnDefaults) {
    const int model = ServerWorld::ModelOf(id);
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& flags = g_vehicleFlags[id];
    flags.damageReady = false;
    for (unsigned char& door : flags.doors) door = 0;
    PrepareDamage(flags, model);
    for (unsigned char& wheel : flags.wheels) wheel = 0;
    for (unsigned char& panel : flags.panels) panel = 0;
    for (unsigned char& light : flags.lights) light = 0;
    flags.blown = false;
    if (resetSpawnDefaults) {
        flags.landingGearDown = true;
        flags.sirensOn = false;
        flags.adjustable = 0;
        flags.turretH = 0.f;
        flags.turretV = 0.f;
    }
}

void VehicleApplyBlownState(uint32_t id, bool blown) {
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].blown = blown;
}

void VehicleApplyTrailerLink(uint32_t vehicleId, uint32_t trailerId, bool attached) {
    if (vehicleId == 0 || vehicleId == 0xFFFFFFFFu || trailerId == 0 || trailerId == 0xFFFFFFFFu ||
        vehicleId == trailerId) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    if (attached) {
        if (auto towerIt = g_vehicleFlags.find(vehicleId);
            towerIt != g_vehicleFlags.end() && towerIt->second.towed != 0 && towerIt->second.towed != trailerId) {
            auto oldIt = g_vehicleFlags.find(towerIt->second.towed);
            if (oldIt != g_vehicleFlags.end() && oldIt->second.towedBy == vehicleId) oldIt->second.towedBy = 0;
        }
        if (auto trailerIt = g_vehicleFlags.find(trailerId);
            trailerIt != g_vehicleFlags.end() && trailerIt->second.towedBy != 0 &&
            trailerIt->second.towedBy != vehicleId) {
            auto oldTower = g_vehicleFlags.find(trailerIt->second.towedBy);
            if (oldTower != g_vehicleFlags.end() && oldTower->second.towed == trailerId) oldTower->second.towed = 0;
        }
        // Separate map lookups so a rehash from the second operator[] cannot invalidate a reference from the first.
        g_vehicleFlags[vehicleId].towed = trailerId;
        g_vehicleFlags[trailerId].towedBy = vehicleId;
    } else {
        if (auto towerIt = g_vehicleFlags.find(vehicleId); towerIt != g_vehicleFlags.end()) {
            if (towerIt->second.towed != 0) {
                auto prev = g_vehicleFlags.find(towerIt->second.towed);
                if (prev != g_vehicleFlags.end() && prev->second.towedBy == vehicleId) prev->second.towedBy = 0;
                towerIt->second.towed = 0;
            }
        }
        auto trailerIt = g_vehicleFlags.find(trailerId);
        if (trailerIt != g_vehicleFlags.end() && trailerIt->second.towedBy == vehicleId) trailerIt->second.towedBy = 0;
    }
}

void VehicleDetachTowedBy(uint32_t vehicleId) {
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    auto it = g_vehicleFlags.find(vehicleId);
    if (it == g_vehicleFlags.end()) return;
    if (it->second.towedBy != 0) {
        auto towerIt = g_vehicleFlags.find(it->second.towedBy);
        if (towerIt != g_vehicleFlags.end() && towerIt->second.towed == vehicleId) towerIt->second.towed = 0;
        it->second.towedBy = 0;
    }
}

void VehicleFlagsResetSession() {
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags.clear();
}

void VehicleRpcSetDoorsUndamageable(uint32_t id, bool undamageable) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].doorsUndamageable = undamageable;
}

void VehicleRpcSetSirensOn(uint32_t id, bool on) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].sirensOn = on;
}

void VehicleRpcSetLandingGearDown(uint32_t id, bool down) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].landingGearDown = down;
}

void VehicleRpcSetHeliRotorSpeed(uint32_t id, float speed) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].heliRotor = speed;
}

void VehicleRpcSetDamageState(uint32_t id, uint8_t objectType, uint8_t part, uint8_t state) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& f = g_vehicleFlags[id];
    f.damageReady = true;
    switch (objectType) {
        case 0: if (part < 6) f.doors[part] = state; break;
        case 1: if (part < 4) f.wheels[part] = state; break;
        case 2: if (part < 4) f.lights[part] = state; break;
        case 3: if (part < 7) f.panels[part] = state; break;
        default: break;
    }
}

void VehicleRpcSetOverrideLights(uint32_t id, uint8_t lights) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].overrideLights = lights;
}

void VehicleRpcSetDirtLevel(uint32_t id, float dirt) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].dirt = dirt;
}

void VehicleRpcSetDamageProof(uint32_t id, bool proof) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].damageProof = proof;
}

void VehicleRpcSetPaintjob(uint32_t id, uint8_t paintjob) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].paintjob = paintjob;
}

void VehicleRpcSetFuelTankExplodable(uint32_t id, bool explodable) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].fuelExplodable = explodable;
}

void VehicleRpcSetWheelStates(uint32_t id, const uint8_t states[4]) {
    if (!id || !states) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& f = g_vehicleFlags[id];
    f.damageReady = true;
    for (int i = 0; i < 4; ++i) f.wheels[i] = states[i];
}

void VehicleRpcSetTrainDerailed(uint32_t id, bool derailed) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].derailed = derailed;
}

void VehicleRpcSetTrainDerailable(uint32_t id, bool derailable) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].derailable = derailable;
}

void VehicleRpcSetTrainDirection(uint32_t id, bool clockwise) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].trainDirection = clockwise;
}

void VehicleRpcSetTrainSpeed(uint32_t id, float speed) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].trainSpeed = speed;
}

void VehicleRpcSetTrainTrack(uint32_t id, uint8_t track) {
    if (!id || track > 3) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].trainTrack = track;
}

void VehicleRpcSetTrainPosition(uint32_t id, float position) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].trainPosition = position;
}

void VehicleRpcSetTaxiLightOn(uint32_t id, bool on) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].taxiLight = on;
}

void VehicleRpcSetHeadlightColor(uint32_t id, uint8_t r, uint8_t g, uint8_t b) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& f = g_vehicleFlags[id];
    f.headR = r;
    f.headG = g;
    f.headB = b;
}

void VehicleRpcSetDoorOpenRatio(uint32_t id, uint8_t door, float ratio) {
    if (!id || door >= 6) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].doorRatio[door] = std::max(0.f, std::min(1.f, ratio));
}

void VehicleRpcSetTurretPosition(uint32_t id, float h, float v) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& f = g_vehicleFlags[id];
    f.turretH = h;
    f.turretV = v;
}

void VehicleRpcSetVariant(uint32_t id, uint8_t v1, uint8_t v2) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& f = g_vehicleFlags[id];
    f.variant = v1;
    f.variant2 = v2;
}

void VehicleRpcGiveSirens(uint32_t id, uint8_t count, uint8_t type, bool f360, bool los, bool rnd, bool silent) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& f = g_vehicleFlags[id];
    f.sirenCount = count <= 8 ? count : 8;
    f.sirenType = type;
    f.siren360 = f360;
    f.sirenLos = los;
    f.sirenRandom = rnd;
    f.sirenSilent = silent;
}

void VehicleRpcRemoveSirens(uint32_t id) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& f = g_vehicleFlags[id];
    f.sirenCount = 0;
    f.sirenType = 0;
}

void VehicleRpcSetSirenPoint(uint32_t id, uint8_t point, float x, float y, float z, uint8_t r, uint8_t g, uint8_t b,
                             uint8_t a, uint32_t minAlpha, bool f360, bool los, bool rnd, bool silent) {
    if (!id || point >= 8) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& f = g_vehicleFlags[id];
    f.siren360 = f360;
    f.sirenLos = los;
    f.sirenRandom = rnd;
    f.sirenSilent = silent;
    VehicleFlags::SirenPoint& p = f.sirenPoints[point];
    p.x = x;
    p.y = y;
    p.z = z;
    p.r = r;
    p.g = g;
    p.b = b;
    p.a = a;
    p.minAlpha = minAlpha;
}

void VehicleRpcSetPlateText(uint32_t id, const std::string& text) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags[id].plate = text.size() > 8 ? text.substr(0, 8) : text;
}

// CVehicleRPCs::SetVehicleNitroActivated (CVehicleRPCs.cpp:675-694).
void VehicleRpcSetNitroActivated(uint32_t id, bool activated) {
    if (!id) return;
    const uint16_t upgrade = ServerWorld::VehicleNitroUpgrade(id);
    if (upgrade == 0) return;
    int count = 0;
    float level = 1.f;
    {
        std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
        VehicleFlags& f = g_vehicleFlags[id];
        if (f.nitroActivated == activated) return;
        f.nitroActivated = activated;
        const float nextLevel = activated ? (f.nitroLevel - 1.0001f) : (f.nitroLevel + 1.0001f);
        f.nitroLevel = std::max(-1.f, std::min(1.f, nextLevel));
        count = f.nitroCount >= 0 ? f.nitroCount : DefaultNitroCount(upgrade);
        level = f.nitroLevel;
    }
    WorldNative::SetVehicleNitroState(id, count, level);
    if (lua_State* L = ActiveVmState()) {
        lua_pushboolean(L, activated ? 1 : 0);
        ActiveVmFireElementEvent(L, "onClientVehicleNitroStateChange", id, 1);
    }
}

// CHandlingRPCs::SetVehicleHandling (CHandlingRPCs.cpp:25-80).
void VehicleRpcSetHandling(uint32_t id, const Entity::VehicleHandlingSync& handling) {
    if (!id) return;
    const bool readSuspension = SupportsSuspensionHandling(ServerWorld::ModelOf(id));
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    ApplyHandlingSync(g_vehicleFlags[id].handling, handling, readSuspension);
}

// CHandlingRPCs::SetVehicleHandlingProperty (CHandlingRPCs.cpp:82-352).
void VehicleRpcSetHandlingPropertyFloat(uint32_t id, uint8_t property, float value) {
    if (!id) return;
    const bool readSuspension = SupportsSuspensionHandling(ServerWorld::ModelOf(id));
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    ApplyHandlingFloatProp(g_vehicleFlags[id].handling, property, value, readSuspension);
}

void VehicleRpcSetHandlingPropertyUint(uint32_t id, uint8_t property, uint32_t value) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    auto& h = g_vehicleFlags[id].handling;
    if (property == 5) h.percentSubmerged = value;
    else if (property == 29) h.handlingFlags = value;
    else if (property == 30) h.modelFlags = value;
}

void VehicleRpcSetHandlingPropertyU8(uint32_t id, uint8_t property, uint8_t value) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    auto& h = g_vehicleFlags[id].handling;
    if (property == 7) {
        if (value != '4' && value != 'R' && value != 'F') value = 'R';
        h.driveType = value;
    } else if (property == 8) {
        if (value != 'D' && value != 'E' && value != 'P') value = 'P';
        h.engineType = value;
    } else if (property == 9) {
        h.numberOfGears = value;
    } else if (property == 15) {
        h.abs = (value != 0);
    } else if (property == 33) {
        // CHandlingRPCs.cpp:344-346 reads animGroup without applying it to the entry; keep wire parity.
        (void)value;
    }
}

void VehicleRpcSetHandlingPropertyVec3(uint32_t id, uint8_t property, float x, float y, float z) {
    if (!id || property != 4) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    auto& h = g_vehicleFlags[id].handling;
    h.centerOfMassX = x;
    h.centerOfMassY = y;
    h.centerOfMassZ = z;
}

// CHandlingRPCs::RestoreVehicleHandlingProperty (CHandlingRPCs.cpp:354-509).
void VehicleRpcResetHandlingProperty(uint32_t id, uint8_t property) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& f = g_vehicleFlags[id];
    ResetHandlingProp(f.handling, f.originalHandling, property);
}

// CHandlingRPCs::RestoreVehicleHandling (CHandlingRPCs.cpp:511-532).
void VehicleRpcResetHandling(uint32_t id) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    VehicleFlags& f = g_vehicleFlags[id];
    f.handling = f.originalHandling;
}

void VehicleApplyEntityAdd(uint32_t id, const Entity::VehicleSpawn& spawn, bool frozen, bool engineOn) {
    if (!id) return;
    {
        std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
        VehicleFlags& f = g_vehicleFlags[id];
        f = VehicleFlags{};
        f.engine = engineOn;
        f.blown = (spawn.blowState != 0);
        f.paintjob = spawn.paintjob;
        f.damageReady = true;
        for (int i = 0; i < 6; ++i) f.doors[i] = spawn.doors[i];
        for (int i = 0; i < 4; ++i) f.wheels[i] = spawn.wheels[i];
        for (int i = 0; i < 7; ++i) f.panels[i] = spawn.panels[i];
        for (int i = 0; i < 4; ++i) f.lights[i] = spawn.lights[i];
        f.variant = spawn.variant;
        f.variant2 = spawn.variant2;
        if (spawn.hasTurret) {
            f.turretH = spawn.turretX;
            f.turretV = spawn.turretY;
        }
        if (spawn.hasAdjustable) f.adjustable = spawn.adjustable;
        if (spawn.hasDoorRatios) {
            for (int i = 0; i < 6; ++i) f.doorRatio[i] = std::max(0.f, std::min(1.f, spawn.doorRatios[i]));
        }
        for (uint16_t upg : spawn.upgrades) {
            unsigned char slot = 0;
            if (SlotFromUpgrade(upg, slot) && slot < 17) f.upgrades[slot] = upg;
        }
        f.plate = spawn.plate.size() > 8 ? spawn.plate.substr(0, 8) : spawn.plate;
        f.overrideLights = spawn.overrideLights;
        f.landingGearDown = spawn.landingGearDown;
        f.sirensOn = spawn.sirensOn;
        f.fuelExplodable = spawn.fuelTankExplodable;
        f.doorsUndamageable = spawn.doorsUndamageable;
        f.damageProof = spawn.damageProof;
        f.frozen = frozen;
        f.derailed = spawn.derailed;
        f.derailable = spawn.derailable;
        f.trainDirection = spawn.trainDirection;
        f.taxiLight = spawn.taxiLightOn;
        if (spawn.hasHeadlightColor) {
            f.headR = spawn.headR;
            f.headG = spawn.headG;
            f.headB = spawn.headB;
        }
        if (spawn.hasHandling) {
            ApplyHandlingSync(f.handling, spawn.handling, SupportsSuspensionHandling(ServerWorld::ModelOf(id)));
        }
        if (spawn.hasSirens) {
            f.sirenCount = spawn.sirenCount <= 8 ? spawn.sirenCount : 8;
            f.sirenType = spawn.sirenType;
            for (const auto& pt : spawn.sirenPoints) {
                if (pt.id >= 8) continue;
                f.siren360 = pt.f360;
                f.sirenLos = pt.losCheck;
                f.sirenRandom = pt.randomiser;
                f.sirenSilent = pt.silent;
                VehicleFlags::SirenPoint& dst = f.sirenPoints[pt.id];
                dst.x = pt.x; dst.y = pt.y; dst.z = pt.z;
                dst.r = pt.r; dst.g = pt.g; dst.b = pt.b; dst.a = pt.a;
                dst.minAlpha = pt.minAlpha;
            }
        }
    }
    if (spawn.sirensOn) WorldNative::SetVehicleSirensOn(id, true);
    if (engineOn) WorldNative::SetVehicleEngineState(id, true);
}

void VehicleForget(uint32_t id) {
    if (!id) return;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    g_vehicleFlags.erase(id);
}

void VehicleApplyOccupiedSync(uint32_t id, const VehicleSync::OccupiedSync& sync) {
    if (!id) return;
    const int model = ServerWorld::ModelOf(id);
    bool sirenChanged = false;
    {
        std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
        VehicleFlags& f = g_vehicleFlags[id];
        if (f.sirensOn != sync.flags.sirenOrAlarm) {
            f.sirensOn = sync.flags.sirenOrAlarm;
            sirenChanged = true;
        }
        f.smokeTrail = sync.flags.smokeTrail;
        f.landingGearDown = sync.flags.landingGearDown;
        f.onGround = sync.flags.onGround;
        f.derailed = sync.flags.derailed;
        if (sync.trainBlock) {
            f.trainPosition = sync.trainPosition;
            f.trainDirection = sync.trainDirection;
            f.trainSpeed = sync.trainSpeed;
            if (sync.trainTrack <= 3) f.trainTrack = sync.trainTrack;
        }
        if (sync.hasTurret) {
            f.turretH = sync.turretX;
            f.turretV = sync.turretY;
        }
        if (sync.hasAdjustable) f.adjustable = sync.adjustable;
        if (sync.hasDoorRatios) {
            for (int i = 0; i < 4; ++i) {
                f.doorRatio[i + 2] = std::max(0.f, std::min(1.f, sync.doorRatio[i]));
            }
        }
        if (sync.syncDoors || sync.syncWheels || sync.syncPanels || sync.syncLights) {
            PrepareDamage(f, model);
            if (sync.syncDoors) {
                for (int i = 0; i < 6; ++i) f.doors[i] = sync.doors[i];
            }
            if (sync.syncWheels) {
                for (int i = 0; i < 4; ++i) f.wheels[i] = sync.wheels[i];
            }
            if (sync.syncPanels) {
                for (int i = 0; i < 7; ++i) f.panels[i] = sync.panels[i];
            }
            if (sync.syncLights) {
                for (int i = 0; i < 4; ++i) f.lights[i] = sync.lights[i];
            }
        }
    }
    NoteElementOnFire(id, sync.onFire);
    if (sirenChanged) WorldNative::SetVehicleSirensOn(id, sync.flags.sirenOrAlarm);
}

void VehicleApplyUnoccupiedSync(uint32_t id, bool engineOn, bool derailed) {
    if (!id) return;
    bool engineChanged = false;
    {
        std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
        VehicleFlags& f = g_vehicleFlags[id];
        if (f.engine != engineOn) {
            f.engine = engineOn;
            engineChanged = true;
        }
        f.derailed = derailed;
    }
    if (engineChanged) WorldNative::SetVehicleEngineState(id, engineOn);
}

void VehicleRpcSetEngineState(uint32_t id, bool on) {
    if (!id) return;
    {
        std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
        g_vehicleFlags[id].engine = on;
    }
    WorldNative::SetVehicleEngineState(id, on);
}

bool VehicleHasUpgrade(uint32_t id, uint16_t upgrade) {
    if (!id || !upgrade) return false;
    unsigned char slot = 0;
    if (!SlotFromUpgrade(upgrade, slot) || slot >= 17) return false;
    if (slot == 8) return ServerWorld::VehicleNitroUpgrade(id) == upgrade;
    std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
    const auto it = g_vehicleFlags.find(id);
    return it != g_vehicleFlags.end() && it->second.upgrades[slot] == upgrade;
}

void VehicleRpcSetUpgrade(uint32_t id, uint16_t upgrade, bool add) {
    if (!id || !upgrade) return;
    unsigned char slot = 0;
    if (!SlotFromUpgrade(upgrade, slot) || slot >= 17) return;
    if (slot == 8) {
        ServerWorld::SetVehicleNitroUpgrade(id, upgrade, add);
    } else {
        std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
        auto& f = g_vehicleFlags[id];
        if (add) {
            f.upgrades[slot] = upgrade;
        } else if (f.upgrades[slot] == upgrade) {
            f.upgrades[slot] = 0;
        }
    }
    WorldNative::SetVehicleUpgrade(id, upgrade, add);
}

void VehicleCopyOutboundSyncState(uint32_t id, VehicleOutboundSyncState& out) {
    out = {};
    if (!id) return;
    {
        std::lock_guard<std::mutex> lock(g_vehicleFlagsLock);
        const auto it = g_vehicleFlags.find(id);
        if (it != g_vehicleFlags.end()) {
            const VehicleFlags& f = it->second;
            out.sirensOn = f.sirensOn;
            out.smokeTrail = f.smokeTrail;
            out.landingGearDown = f.landingGearDown;
            out.derailed = f.derailed;
            out.hasHydraulics = f.upgrades[9] == 1087;
            out.turretH = f.turretH;
            out.turretV = f.turretV;
            out.adjustable = f.adjustable;
            for (int i = 0; i < 4; ++i) {
                out.doorRatio[i] = std::max(0.f, std::min(1.f, f.doorRatio[i + 2]));
            }
        }
    }
    out.onFire = IsElementOnFireFlag(id);
}

}  // namespace WorldRPG::Script

// Strong definition. A weak InstallVehicleLua in another translation unit resolves to this one.
extern "C" void InstallVehicleLua(lua_State* L) { WorldRPG::Script::BindVehicleLua(L); }
