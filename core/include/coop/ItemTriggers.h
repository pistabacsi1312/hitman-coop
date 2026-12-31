#pragma once

// What sets every gadget off (0.15.0 sync fix 26): bombs, gas, flashes, EMPs, tasers, breaching charges, audio
// distractions, radios, alarms, firecrackers, flares, fire extinguishers, gas flasks. Read out of all of the game's
// 1,553 items, one by one. An item is made of small parts wired to each other; for each of these, the part that
// sends the signal "it goes off" (watch, pin) and what makes the same item do so in the other game (act). Parts
// are named by their way down from the item (PartKey), the same in both games.

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string_view>

namespace coop {

// A part inside another: the item itself is c_ItemKey.
inline constexpr uint64_t c_ItemKey = 1;
inline constexpr uint64_t PartKey(uint64_t p_In, uint64_t p_Id) { return (p_In ^ p_Id) * 0x100000001B3ull + 0x9E3779B97F4A7C15ull; }
// Back to what a part is in, from its key and its own id.
inline constexpr uint64_t PartParent(uint64_t p_Key, uint64_t p_Id) { return ((p_Key - 0x9E3779B97F4A7C15ull) * 0xCE965057AFF6957Bull) ^ p_Id; }

inline constexpr const char* c_TriggerPins[] = { "Trigger", "In", "SetTrue", "SetFalse", "TriggerSmallExplosion", "TriggerMediumExplosion", "Signal" };

struct ItemTrigger {
    uint64_t watch;   // the part that says so
    uint32_t pin;     // its signal
    uint64_t act;     // the part to tell in the other game
    uint8_t actPin;   // c_TriggerPins
    bool blast;       // it hurts those around it (in the game of who set it off)
};

// (In the order of the first two.)
inline constexpr ItemTrigger c_ItemTriggers[] = {
    { 0x079504652632C8A4ull, 0x81A72B79, 0xDBE53A839CD0708Aull, 0, true }, // Letterbomb Remote Explosive
    { 0x07E6AE90C2686099ull, 0x81A72B79, 0xC12BD20C5C73EC53ull, 0, true }, // ICA Device RubberDuck Remote Explosive Platform S
    { 0x11F79DA4387633F3ull, 0x81A72B79, 0x0B693F2EDF827098ull, 4, true }, // (Grenade) Explosive Pen Sambuca
    { 0x125B92F0075FC860ull, 0xED6A6AE1, 0x945AD9B7E3C0F57Aull, 0, false }, // Wrath Proximity Flash
    { 0x126626862D27ECA5ull, 0xAC61B818, 0x451C8E184324B712ull, 0, true }, // ICA Device Modular Proximity Micro Taze
    { 0x164ACD93AB4A2063ull, 0x81A72B79, 0xBA00D2AF072F2445ull, 0, true }, // ICA Device Modular Proximity Explosive
    { 0x1793D51220D96339ull, 0x81A72B79, 0x02262197C74E78D9ull, 0, true }, // ICA Device Sports A RubberDuck Remote Knockdown
    { 0x1847325B71AE343Bull, 0x81A72B79, 0xDC53A7F4FF5F9475ull, 0, false }, // (Device-Outbreak) Remote Emetic Gas
    { 0x18C22E638B07F2E1ull, 0xAC61B818, 0x7B58FA1FECF20737ull, 2, false }, // (Gadget) Rockstar_Pyro
    { 0x1919B0BE83E6EBDAull, 0x81A72B79, 0x4A8B138372C32F98ull, 0, true }, // Gadget_Shamrock_RandomFigurine
    { 0x196194D0B20FC9D2ull, 0x81A72B79, 0x2CABFFEF05EF29F0ull, 0, true }, // ICA Device RubberDuck Proximity Explosive
    { 0x199B575A0A5CED5Full, 0x81A72B79, 0xEF897904667FA832ull, 0, false }, // (Outbreak) Cure Grenade
    { 0x1CB13E1BFD99381Bull, 0xAC61B818, 0x25CFEF2C21C103D1ull, 2, false }, // (Gadget) Squeaky Toy Doll
    { 0x1D7D98E74BE1B2ACull, 0x81A72B79, 0x5E169BE40DE0F95Eull, 0, true }, // ICA Device Napoleon Figure Remote Explosive
    { 0x1F5140BE774DC0C1ull, 0x81A72B79, 0xE40FDAA46FE67546ull, 0, true }, // ICA Device Modular Proximity Concussion
    { 0x1F9C4A9535FD9869ull, 0xAC61B818, 0xEEEB53D0C685576Full, 2, false }, // (SHAMROCK) Gadget_Streamer_Board_A
    { 0x1FC6A119CADCE72Aull, 0xAC61B818, 0x4077E974A21C7B24ull, 2, false }, // Gadget Wristwatch Alarm
    { 0x2006F0407A63309Cull, 0xAC61B818, 0xD0F3723BA26D98EEull, 2, false }, // (Gadget) Rockstar_Pyro
    { 0x24AF7BE09B3E09C3ull, 0x81A72B79, 0xD527FA5062E92BA5ull, 0, true }, // ICA Device Modular Proximity Explosive S3
    { 0x262971D4F74FA44Cull, 0x81A72B79, 0x262971D4F74FA44Cull, 1, false }, // (Grenade) Emetic
    { 0x2632CF3207DC4598ull, 0x81A72B79, 0xB667D2B07A7E3B4Full, 0, true }, // ICA Device Modular Breach Charge
    { 0x27A366101633BB9Aull, 0x81A72B79, 0xE47A21AE3C0C10D5ull, 4, true }, // QuestItem_GunPowder_Pouch
    { 0x280653A02F199406ull, 0x81A72B79, 0x3178CF1953C1C9FCull, 0, false }, // ICA Device Filur RubberDuck Proximity Emetic
    { 0x2C57A267A0AD35EEull, 0x81A72B79, 0xE4B039844A66EB7Cull, 0, true }, // Micro Proximity Explosive
    { 0x2C6F4A725D7CA2C1ull, 0x81A72B79, 0x681622A6AB394D96ull, 4, true }, // Jerry_Can
    { 0x2CCBB5D599503A2Cull, 0x81A72B79, 0x6B45AE9EE83693B3ull, 0, true }, // ICA Device Modular Breach Charge S2
    { 0x2D6AEDFE70A77AE2ull, 0x81A72B79, 0x9955974D1722404Dull, 4, true }, // Fragmentation Grenade
    { 0x2E1E0B851CFEDD4Cull, 0x81A72B79, 0x2E1E0B851CFEDD4Cull, 1, true }, // (Filur) Grenade Cure Gas
    { 0x2F098E792EE756C0ull, 0x81A72B79, 0x6AA567168F07D869ull, 1, true }, // Explosive Shaman Powder
    { 0x2F38B5129C98C73Aull, 0x81A72B79, 0x2F38B5129C98C73Aull, 1, false }, // ICA Device Frentini RubberDuck Remote Distraction
    { 0x30EF75EFAA08105Eull, 0x81A72B79, 0x6EBEC20561CCCF2Cull, 0, true }, // (S3) ICA Device Semtex Remote Explosive MK III
    { 0x31B0C868BA092A23ull, 0x81A72B79, 0xD2E9EDB9C66BA958ull, 0, true }, // ICA Device RubberDuck Remote Concussion
    { 0x32D63C6A6FF6B2CCull, 0xED6A6AE1, 0x14DD1C183405769Eull, 0, false }, // ICA Device Sambuca RubberDuck Proximity Flash
    { 0x35769A2884C37956ull, 0x81A72B79, 0xE644DA45F3B8F004ull, 0, true }, // ICA Device Explosive Phone
    { 0x35C93F812F7E4A25ull, 0x81A72B79, 0x120FB6F5A5A4790Cull, 0, false }, // (Device) Remote Cure Gas Large
    { 0x3650C0F7D451CFBDull, 0xED6A6AE1, 0x929675F6E6D043CBull, 0, false }, // (Flash) Robot Lil' Flashy
    { 0x3A61A0D8406B3D54ull, 0x81A72B79, 0x279DB8C2B4FCA370ull, 6, true }, // Octane Booster
    { 0x3C2E5FD30D0912CAull, 0x81A72B79, 0xBBC0A4CED6B0BB62ull, 0, true }, // Gadget_Shamrock_RandomFigurine
    { 0x3CC17DF919248E86ull, 0x81A72B79, 0x3CC17DF919248E86ull, 1, false }, // (Gadget) Hand Flare
    { 0x3D64394C90F19648ull, 0xED6A6AE1, 0x1062FFF478FEFFF2ull, 0, false }, // ICA Device Modular Remote Flash
    { 0x3DDF19196EAC050Eull, 0x81A72B79, 0x47472C23BA9DCF9Cull, 0, true }, // ICA Device Modular Proximity Explosive S2
    { 0x3F91B0A987F47A2Full, 0x81A72B79, 0xFAEE4B0629C84B41ull, 0, true }, // Remote Explosive S3
    { 0x3FAF8AD11B7052AFull, 0x81A72B79, 0xFF915D038ECA40CCull, 4, true }, // ICA Impact Explosive
    { 0x420D60A9B8925247ull, 0x81A72B79, 0x336A0E71737D7739ull, 0, true }, // ICA Device RubberDuck Remote Explosive S2
    { 0x432AA74A2CEF8992ull, 0x81A72B79, 0xBD1D39A7CC034F30ull, 0, true }, // ICA Device RubberDuck Remote Explosive
    { 0x436011AADB7486CCull, 0x81A72B79, 0xCA02CBC3010FDBD2ull, 0, true }, // Prop_Explosive_Dynamite_Bellini
    { 0x44E9BE886A0899C8ull, 0xED6A6AE1, 0xD9E55CEAE8D6CE72ull, 0, false }, // ICA Device Flash Phone
    { 0x471FEA662F8DB04Dull, 0x81A72B79, 0x471FEA662F8DB04Dull, 1, false }, // (Outbreak) Cure Grenade Flash
    { 0x47EDC412BD38F29Aull, 0x342170C0, 0xA063379F2955884Dull, 0, false }, // Archetype Mine
    { 0x4997AA4D73B04B98ull, 0x81A72B79, 0x296106F970DAD94Full, 0, true }, // ICA Device Remote Breach Grenade
    { 0x49B80B742A051E68ull, 0x81A72B79, 0xC2C1AB73908FA832ull, 0, true }, // ICA Device Sports B RubberDuck Remote Explosive
    { 0x4B088324291CADAFull, 0x81A72B79, 0xA03A7658AA104A6Dull, 0, false }, // ICA Device Modular EMP Charge Mini
    { 0x4CD92869FAEFF742ull, 0xAC61B818, 0x4EA52FCA54E9B7C5ull, 0, true }, // ICA Device Modular Remote Micro Taze
    { 0x4DC274158CF901E3ull, 0x81A72B79, 0x2B9F7C1AA8E95CC5ull, 0, true }, // ICA Device Tripwire Explosive
    { 0x530312F222B0AEAEull, 0x81A72B79, 0x530312F222B0AEAEull, 1, false }, // Pouch Flash
    { 0x53230412E0F79403ull, 0xAC61B818, 0x6CB01C3D325B0614ull, 0, true }, // ICA Device Modular Remote Taze
    { 0x55CD815AD3555413ull, 0x81A72B79, 0x38BDD594C546EE35ull, 0, true }, // ICA Device Modular Remote Explosive Wolverine
    { 0x57E07B71620F6C1Cull, 0x81A72B79, 0xFD48704E204B1562ull, 0, true }, // ICA Device C4 Remote Explosive
    { 0x58A7FA15421AC468ull, 0x81A72B79, 0xA49F780034AB7DDEull, 0, true }, // ICA Device RubberDuck Remote Explosive Classic
    { 0x59624D05831A84B6ull, 0x81A72B79, 0x1A4721A2B3C83E88ull, 0, true }, // Military Remote Explosive
    { 0x5A13D64593A03E5Full, 0x81A72B79, 0x24D1E11EFCBE96BCull, 4, true }, // (Grenade) Explosive Pen
    { 0x5E6F530D4F74076Bull, 0x81A72B79, 0xFA9F6A4EE468FD60ull, 5, true }, // Melee_Molotov_Cocktail
    { 0x5ECF76546CAAC893ull, 0x81A72B79, 0xAE188E7B989865B5ull, 0, true }, // ICA Device Tomorrowland RubberDuck Proximity Explosive
    { 0x63963D50DE674CD9ull, 0x81A72B79, 0xE4E27B6F81766E1Bull, 0, false }, // (Outbreak) Device Proximity Gas Sick
    { 0x652C41948384603Eull, 0x81A72B79, 0x3AF92A7C24440F8Cull, 0, true }, // ICA Device Grog RubberDuck Proximity Explosive
    { 0x662872B5CBBD2004ull, 0x81A72B79, 0xC171014B3BBFF669ull, 0, false }, // (Device) Remote Cure Gas Small
    { 0x698729A88EBE9B0Aull, 0x81A72B79, 0x698729A88EBE9B0Aull, 1, true }, // (Grenade) Freeze Ghost
    { 0x6A6C0FC586DFCC8Dull, 0x81A72B79, 0x27351A33C3A5F297ull, 0, true }, // Device Ghost RubberDuck Explosive Armed
    { 0x6D4C974D1BA60147ull, 0x81A72B79, 0x12A285AFB4CD6A39ull, 0, true }, // Micro Remote Explosive
    { 0x6DF93DB88FF9020Full, 0x81A72B79, 0x44FE2C1F38CB1C2Cull, 4, true }, // Explosive Snow Globe
    { 0x6EC2A2735A5FC7EBull, 0x81A72B79, 0x0CD122A4014BD66Cull, 0, true }, // (S3) ICA Device Modular Breach Charge MKIII
    { 0x6F312BFF8008E142ull, 0x81A72B79, 0x168CE03E0CDDBEA0ull, 0, true }, // ICA Device Devil RubberDuck Remote Explosive
    { 0x727C0550C69B7064ull, 0x81A72B79, 0x6CC57036D766B826ull, 0, true }, // Car Bomb Remote Explosive
    { 0x74688FF0D05F7CD8ull, 0x81A72B79, 0x33E072C8A72ED086ull, 0, false }, // (Device) Remote Sedative Gas
    { 0x75D0F6104BE5961Eull, 0x81A72B79, 0x75D0F6104BE5961Eull, 1, false }, // Prop_Gadget_Fireworks_Flash
    { 0x75FEC452ADACCA20ull, 0x81A72B79, 0x12EFED63207F9576ull, 0, true }, // Xmas Gift Remote Explosive
    { 0x76F9A874292B4753ull, 0x81A72B79, 0x8D6057E2B524B0FDull, 0, false }, // (Device) Remote Emetic Gas
    { 0x77ECB1499F140186ull, 0x81A72B79, 0xD0B9DA402E559174ull, 0, true }, // ICA Device RubberDuck Proximity Explosive S2
    { 0x787E8D60BDF0F1C0ull, 0x81A72B79, 0xFD90D256AAC61377ull, 2, true }, // Propane Flask
    { 0x7C4AF37F3F542704ull, 0xAC61B818, 0xEE5ACF18ED0AECE6ull, 2, false }, // Gadget Wristwatch Alarm
    { 0x7F9FE8E602184FD0ull, 0x81A72B79, 0x02D73F848E5778A2ull, 1, true }, // Melee_FireExtinguisher
    { 0x7FDDED395559E6B4ull, 0x81A72B79, 0x84432AC86984C952ull, 0, false }, // (Outbreak) Device Proximity Gas Sedative
    { 0x808CB7B421F9A81Dull, 0x81A72B79, 0xB7AE6404C23CBCE7ull, 0, true }, // Remote Explosive S2
    { 0x827565C425B0D758ull, 0xAC61B818, 0x61702A1F29D3D097ull, 0, true }, // ICA Device Modular Proximity Taze
    { 0x847FCD6BCE04EB0Bull, 0x81A72B79, 0x60651C8524578300ull, 4, true }, // Explosive Golf Ball
    { 0x86E0ED1D063D184Aull, 0x1544EC99, 0x86E0ED1D063D184Aull, 2, false }, // RadioDistraction
    { 0x86E0ED1D063D184Aull, 0x31FF04ED, 0x86E0ED1D063D184Aull, 3, false }, // RadioDistraction
    { 0x88917131FA29836Dull, 0x81A72B79, 0xDB073C390A25427Aull, 5, true }, // Nitroglycerin
    { 0x88DCCA823D712B94ull, 0x81A72B79, 0x500AE58CA5A2D9D6ull, 0, true }, // Bellini Figure Remote Explosive
    { 0x8ABB60CEEF71A2CDull, 0x81A72B79, 0x0BE5E5778D6EC157ull, 0, true }, // ICA Device RubberDuck Remote Explosive STA
    { 0x8AE03A59FBB540E3ull, 0x81A72B79, 0x454D94ECFF8A07C5ull, 0, true }, // ICA Device Dragon RubberDuck Remote Explosive
    { 0x8BED42B6429E8A75ull, 0x342170C0, 0x54AF3AA93DF82122ull, 0, false }, // ICA Device Modular Music Distraction
    { 0x9095DD42396E4B98ull, 0x1544EC99, 0x9095DD42396E4B98ull, 2, false }, // (Gadget) Power Bait
    { 0x90DBB54E3480AA52ull, 0x81A72B79, 0x90DBB54E3480AA52ull, 1, false }, // (Grenade) Emetic
    { 0x911025F135339AE2ull, 0xAC61B818, 0x06E1472C079BCF25ull, 0, true }, // ICA RFID Taze
    { 0x91717AEA84A50C58ull, 0x81A72B79, 0x91717AEA84A50C58ull, 1, false }, // (Grenade) Flash
    { 0x92245067273ED1B7ull, 0x81A72B79, 0x379B0BD7CBAE1DE9ull, 0, true }, // ICA Device RubberDuck Remote Explosive Creator A
    { 0x92570C9DF76A72FDull, 0x1544EC99, 0x92570C9DF76A72FDull, 2, false }, // (Gadget) Firecracker (the big one)
    { 0x9792AC4D137F8416ull, 0x81A72B79, 0xFDC3B3B5575F1E44ull, 0, true }, // Device Ghost RubberDuck Explosive
    { 0x980ED0C3EF338DAAull, 0x81A72B79, 0xCC78FEA44AF2032Bull, 0, false }, // (Outbreak) Device Proximity Cure Gas Large
    { 0x983682246629B671ull, 0x81A72B79, 0x983682246629B671ull, 1, false }, // Chloroform Flask
    { 0x99849D2838E59E9Eull, 0x81A72B79, 0x99849D2838E59E9Eull, 1, false }, // (Grenade) Tomorrowland
    { 0x9A755DCE60DB1E8Bull, 0x81A72B79, 0x9A7125337236CF8Dull, 0, true }, // ICA Device Semtex Remote Explosive
    { 0x9B1554571301DF49ull, 0xAC61B818, 0xC8B96F875126BD16ull, 0, true }, // Gadget_Shamrock_RandomFigurine
    { 0x9DFD8F142659711Dull, 0x81A72B79, 0x12FFDB24C23B11E7ull, 0, true }, // ICA Device RubberDuck Proximity Explosive S3
    { 0x9F677841BBF9C635ull, 0x342170C0, 0xF4A94D430F604162ull, 0, false }, // ICA Device Modular Audio Distraction S2
    { 0xA0618EE03FA9CA36ull, 0x81A72B79, 0xBDC027568C2243E9ull, 4, true }, // Evergreen OilSpill Canister
    { 0xA0C6106270195FB9ull, 0xAC61B818, 0x9442C03276A6A226ull, 0, true }, // Gadget Electricity Car Battery
    { 0xA0E991C819D45D9Full, 0x81A72B79, 0xE8CFC0CDB566DC71ull, 0, true }, // ICA Device Semtex Proximity Explosive
    { 0xA2AFCF9E16CF477Dull, 0x342170C0, 0xBD1F365521ADE2BAull, 0, false }, // ICA Device Modular Audio Distraction
    { 0xA2EB08814DC76145ull, 0x81A72B79, 0xC61124B2F75CF322ull, 4, true }, // (Grenade) Concussion
    { 0xA3FC159F15E57E9Dull, 0x81A72B79, 0x4C50C59BDFE52C67ull, 0, true }, // Exploding_Watch_Battery
    { 0xA6C47EBCCE7F33B0ull, 0xAC61B818, 0xE70019B44BE5B94Aull, 2, false }, // Squeaky Toy Kiwi
    { 0xA8EC7195FCE87E93ull, 0x81A72B79, 0x601F7A1F48B684BDull, 0, false }, // ICA Device Greentini RubberDuck Proximity Sedative
    { 0xAB0A7FF548D56BABull, 0x81A72B79, 0xBD910DD7738C9620ull, 5, true }, // Melee_Grog_ExplosiveRumBottle
    { 0xAC89CC0DD0DC622Cull, 0x342170C0, 0x65B3F53AF194F103ull, 0, false }, // ICA Device Micro Audio Distraction
    { 0xAD9D8AE45DD1B34Bull, 0xAC61B818, 0x5A2D5319FF3B23C1ull, 2, false }, // (Gadget) Squeaky Toy Doll
    { 0xB5019F01C6545B8Eull, 0x81A72B79, 0xB5019F01C6545B8Eull, 1, true }, // (Grenade) Flash Ghost
    { 0xB596EC2D5B2B584Cull, 0x81A72B79, 0x0C2D25B79F49A252ull, 0, true }, // Wolverine C4 Explosive
    { 0xB776DAF7DB9F171Bull, 0xAC61B818, 0x82D26B3EC6622ED1ull, 2, false }, // Squeaky Toy Kiwi
    { 0xB919D528C5805819ull, 0x81A72B79, 0x58F3569D18817AD3ull, 0, true }, // ICA Device Geforce A RubberDuck Remote Explosive
    { 0xB96ED52FED627DCDull, 0x81A72B79, 0x5A8BDA23836C848Aull, 0, true }, // ICA Device Baiju RubberDuck Proximity Concussion
    { 0xBA532BB49E6995B4ull, 0x81A72B79, 0xA1876A7179E2A95Aull, 0, true }, // ICA Device TGA_B RubberDuck Proximity Explosive
    { 0xBAC32B7CECA55C60ull, 0x81A72B79, 0xF6B353EA18011836ull, 0, true }, // Device Ghost Remote Explosive Ver2
    { 0xBAE446D10CD6D87Dull, 0x1544EC99, 0xBAE446D10CD6D87Dull, 2, false }, // Sloth Audio Sedative Proximity Mine
    { 0xBB560B1E3986CFBDull, 0x81A72B79, 0x80C0CB4FF75A8A87ull, 0, true }, // ICA Device Modular Proximity Explosive Purple A
    { 0xBBB3DD5DC84C8005ull, 0x81A72B79, 0x05FFAE7CD6D6FBB2ull, 0, true }, // ICA Device RubberDuck Remote Concussion Collectors
    { 0xBC225D797D899644ull, 0x81A72B79, 0x4B5E63F908FE9CAAull, 0, true }, // ICA Device RubberDuck Remote Explosive Hitman V
    { 0xBEC13B4E63E2AAF9ull, 0xED6A6AE1, 0x1F08DF69ECF481FFull, 0, false }, // ICA Device TGA_A RubberDuck Remote Flash
    { 0xC13ABD212BAFEDC8ull, 0x81A72B79, 0xABF8E551187BF8BDull, 0, false }, // (Outbreak) Device Proximity Cure Gas Smalll
    { 0xC26C5C517A2F20ADull, 0xED6A6AE1, 0x9A2E75DA0EC2377Bull, 0, false }, // (Flash) Robot Lil' Flashy Sambuca
    { 0xCCA6331F13CB46A7ull, 0x81A72B79, 0x5773D88BC2CFB314ull, 4, true }, // (Grenade) Explosive Pen Ancestral
    { 0xCD05020C64404D95ull, 0xAC61B818, 0x395B48398CCDFFB3ull, 2, false }, // (SHAMROCK) Gadget_Streamer_Board_A
    { 0xD1AA82129316090Eull, 0x81A72B79, 0xD7DCE8AD8E59DB9Cull, 0, true }, // ICA Device RubberDuck Remote Explosive T
    { 0xD4EF11572A812F4Eull, 0x81A72B79, 0xFBBE169E6D183A5Cull, 0, true }, // ICA RFID EXPLOSIVE
    { 0xD6186914F99820BBull, 0x81A72B79, 0x5AA91C2AA17D44F0ull, 4, true }, // QuestItem_ExplosiveCompound
    { 0xD6C91307B75A9642ull, 0x81A72B79, 0x640F539A1D70B7A0ull, 0, true }, // (S3) ICA Device Semtex Proximity Explosive MK III
    { 0xDA1AF8E1ED54C255ull, 0x81A72B79, 0x33B9B7FCD5676F22ull, 0, true }, // ICA Device Pomada RubberDuck Proximity Concussion
    { 0xDE13E70BB7DC0BA0ull, 0x81A72B79, 0xCBA752DC4AC9D2FEull, 0, false }, // (Outbreak) Device Proximity Gas Lethal
    { 0xE154AA0DE37433E9ull, 0x81A72B79, 0x8C3182E1DD87C5E3ull, 0, true }, // ICA Device LuckyCat Proximity Explosive
    { 0xE1ADD8714AB5CEC3ull, 0x81A72B79, 0x2B519D39BCA58CA5ull, 0, true }, // ICA Device Modular Remote Explosive
    { 0xE420FA56E7DE9383ull, 0x81A72B79, 0xF3582C71023834E5ull, 0, true }, // Archetype c4 remote explosive
    { 0xE8D68F87B1443E9Dull, 0x81A72B79, 0x35186E3D217EB7E4ull, 0, false }, // (Filur) Device Remote Cure Gas
    { 0xE9F22EC4AE9890AFull, 0x81A72B79, 0x4EF6C5C73AA67ACCull, 4, true }, // Explosive Baseball
    { 0xEAB385BB7C036428ull, 0x81A72B79, 0x6351FBDD7FE4ACB2ull, 0, false }, // ICA Device Shamrock RubberDuck Remote EMP
    { 0xEB4F9CACA21E59C3ull, 0x81A72B79, 0xAF71A3B8CD31A778ull, 0, true }, // ICA Device Modular Proximity Concussion MK III
    { 0xEE6DD390893E2C70ull, 0x81A72B79, 0xB54CF3B5DBE8BE8Eull, 0, false }, // (Device) Remote Lethal Gas
    { 0xEF34EABC93261990ull, 0x81A72B79, 0x6B6E418EB2977D8Aull, 0, false }, // ICA Device Modular Proximity EMP Charge
    { 0xEF9F1E7B8C41C11Aull, 0x81A72B79, 0xF6626EA72DFC7D85ull, 0, true }, // ICA Device Remote Concussion
    { 0xF3B603F450547088ull, 0x81A72B79, 0x7364954C4EF68692ull, 0, true }, // Makeshift Remote Explosive
    { 0xF3D871318A2767FFull, 0x81A72B79, 0xF3D871318A2767FFull, 1, false }, // (Grenade) Flash S3
    { 0xF6D1256D5C80E150ull, 0x81A72B79, 0x313304507DD81E8Aull, 0, true }, // Action figure proximity explosive
    { 0xF6E143C9C42BC184ull, 0x81A72B79, 0xB58D53D5EB09846Aull, 0, true }, // SONY PREORDER WHITE REMOTE RUBBERDUCK EXPLOSIVE
    { 0xF7E5239223B384D1ull, 0x342170C0, 0x4FB83B031DD1214Eull, 0, false }, // Device Ghost Proximity AudioDistraction Armed
    { 0xF84E3108CF5749D2ull, 0x81A72B79, 0x8553B29AF4C5A9F0ull, 0, true }, // Lust Remote Explosive
    { 0xF8E1C864AE60658Full, 0x81A72B79, 0xDBE095A747300722ull, 0, false }, // (Device) Device Cure Gas Remote Audio Distraction
    { 0xF93F4559B321114Eull, 0x81A72B79, 0x43C23ECFB97DD354ull, 0, false }, // Prop_Grenade_EmeticGas
    { 0xFAB68C3678911134ull, 0x81A72B79, 0xDBA677F252A54DD7ull, 4, true }, // Melee_Grog_RiggedGunpowder
    { 0xFF4A3127E6285681ull, 0x81A72B79, 0x41A6B65B60C6BEDBull, 0, true }, // ICA Device RubberDuck Remote Explosive Showcase A
};

// Things that break when they hit someone or something.
inline constexpr std::string_view c_FragileItems[] = {
    "004ecac9-6aee-4b30-a073-4399a94535d8", // Melee_Full_SodaCan
    "0f901c2c-3bcc-42f8-abc0-1f9b81fcd72f", // Melee_CigarBox
    "1279b3db-4afc-4ceb-8b00-a3c2414b0b72", // Melee_Purple_EasterEgg
    "14bf3a3c-54c7-4c98-9452-1e7f67da09bf", // Tool_Rusty_Nail_OneTimeUse
    "22183fd3-d837-47c6-9c44-05637300af93", // Melee_Coconut
    "25bc1a6d-c618-43ee-9c1f-81347ed430a6", // Melee_Burger
    "31f36818-623f-4c92-892f-d7b19bb325e1", // Melee_Bust_Hokkaido
    "32243e45-9d17-412e-9b6a-53df25b3add3", // Melee_Pretzel
    "33fb5d0e-9726-45f1-934f-e071515df2b3", // Melee_SpaghettiSandwich
    "45c0ccfe-1ac3-4747-9571-fe7588fe6971", // QuestItem_Sugar
    "46f0749f-8775-447c-bcac-45e2e40a505d", // Tool_Rusty_Nail_OneTimeUse_EG
    "4ec12492-e385-424d-9f23-6f605501242d", // Melee_Yellow_EasterEgg
    "4fad7437-59e9-4ca9-9b31-a6d97484216b", // (Melee) Small Violin
    "4fbe2d58-5088-4155-805f-fe4c5789b8bb", // Melee_Full_SodaCan_Jester
    "51f592f4-a9a6-47a7-8143-113bc57ebf45", // Melee_Holipot
    "58dad7ea-f047-469f-92a1-d915a462c14c", // Pumpkin (small)
    "5952b621-fee9-4699-809c-8889abadfdb8", // Melee_BlueBerryMuffin
    "5cc4d1ea-b4fa-4667-ba3a-b6e859f03059", // Melee_Brick
    "6294f1c4-68db-477f-b7c9-8c9825c077a1", // Tool_Rusty_Metal_Rod_OneTimeUse
    "6400f6b0-e5c7-4c3d-b927-c0033577feaa", // Melee_Grog_ExplosiveRumBottle
    "683e2888-9e57-4ab8-a56e-38836585298d", // Melee_SnowGlobe_Gecko
    "72cb6124-36eb-4c25-8da0-78d4c5fac459", // Melee_Durian
    "7b25ebd9-3993-4be5-88d4-e9b308498be7", // Melee_Jar_Bellini_A
    "81654161-7711-4985-8056-8651a381d3ca", // Melee_Rake
    "84f50c4c-de1d-41f3-8021-1cba7df987cd", // Melee_Soap
    "97d74fa2-4832-4186-a447-c4b2e37d537a", // Melee_Bust
    "a42123a6-75ea-4687-96cf-b099a49d3529", // Melee_CrystalBall
    "a6706101-3aaf-4797-a0f8-a5b6aac9cdfe", // (Melee) Snow Ball
    "a83349bf-3d9c-43ec-92ee-c8c98cbeabc1", // Melee_Molotov_Cocktail
    "af8a7b6c-692c-4a76-b9bc-2b91ce32bcbc", // Nitroglycerin
    "afd1f201-d2a5-4d40-80b1-d81b0d9d2541", // Melee_Full_SodaCan_Jitter
    "b1b40b14-eded-404f-b933-c4da15e85644", // (Melee) Icicle OneTimeUse
    "c008f9ce-4029-4ab4-a9c3-52868fe810ff", // Melee_ColoredSmoke
    "c19f796e-e23f-4429-a046-47ed3d324359", // Melee_Full_SodaCan_Thwack
    "c6e9414e-e2ce-470a-95bd-14cd25225878", // Melee Cocaine Brick
    "c88a59cd-d5cc-4435-a3f1-2312abcc817e", // Melee_Faberge_egg
    "cdfe7f81-a275-4279-b126-71f93dda32bf", // Melee Bloody Cocaine Brick
    "ce8e7099-e60d-47e8-bfd6-4918777f2c8b", // Melee_ToyTank
    "d2f4e54f-1eb8-482d-9732-a9159b1a9229", // Colombia Melee Cocaine Bus
    "de69ce1e-a24d-4acc-895f-4c3a71f47ba8", // Melee_Full_SodaCan_Japanese
    "ecf022db-ecfd-48c0-97b5-2258e4e89a65", // Tool_Screwdriver_Rusty_OneTimeUse
    "fb750df8-cf61-41fc-bba5-2791723c94ce", // (SUMMER) Melee_Water_Balloon_A
};

// What is left on the floor by a tool: the game makes it as an item of its own.
inline constexpr std::string_view c_SpilledItems[] = {
    "47aa826f-aa36-49ae-9766-7878c12f5680", // Evergreen OilSpill Puddle
    "85623a9b-fa48-4206-8251-b4341a9472c7", // Evergreen WaterSpill Puddle
    "e505f42c-fd7c-46ae-9e01-7a21441e2ff0", // Oilspill
};

inline bool IsFragile(std::string_view p_Id) { return std::binary_search(std::begin(c_FragileItems), std::end(c_FragileItems), p_Id); }
inline bool IsSpilled(std::string_view p_Id) { return std::binary_search(std::begin(c_SpilledItems), std::end(c_SpilledItems), p_Id); }

inline const ItemTrigger* FindItemTrigger(uint64_t p_Watch, uint32_t p_Pin) {
    const auto* s_It = std::lower_bound(std::begin(c_ItemTriggers), std::end(c_ItemTriggers), p_Watch, [&](const ItemTrigger& a, uint64_t k) { return a.watch < k || (a.watch == k && a.pin < p_Pin); });
    return s_It != std::end(c_ItemTriggers) && s_It->watch == p_Watch && s_It->pin == p_Pin ? s_It : nullptr;
}

// Whether a part has any signal worth hearing.
inline bool IsTriggerPart(uint64_t p_Key) {
    const auto* s_It = std::lower_bound(std::begin(c_ItemTriggers), std::end(c_ItemTriggers), p_Key, [](const ItemTrigger& a, uint64_t k) { return a.watch < k; });
    return s_It != std::end(c_ItemTriggers) && s_It->watch == p_Key;
}

} // namespace coop
