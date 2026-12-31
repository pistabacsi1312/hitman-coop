#pragma once

// Every quest item of every map (0.15.0 sync fix 25), by repository id. From the game's own item list (what it
// keeps in 47's quest storage, or marks as a quest item, a key or a keycard) and from its level files, map by
// map: what a level checks 47 is carrying (ZHeroItemCondition) and what it reacts to when picked up (OnPickup of
// its spawner). On top of what missions and challenges name (ObjectiveItems.h, ChallengeItems.h).

#include <algorithm>
#include <iterator>
#include <string_view>

namespace coop {

// Picked up by one, the other gets one too.
inline constexpr std::string_view c_MapFinds[] = {
    "003eaa48-c962-4cf4-809d-85000666a168", // Berlin, New York: QuestItem Fox ScribbledNote
    "007a63ae-5276-4ae4-a8d0-130f58145554", // Key (The Island Ramparts Security Room)
    "01048280-0358-4f0a-95b7-1f9f665c1648", // Bangkok, Sapienza: Insecticide
    "02cfe104-ffa5-44d4-b573-b2a0397f1603", // Ambrose Island: Intelitem Dugong SpyNote
    "043470c5-6363-4105-a640-2c7fdd5623be", // Bangkok: QUESTITEM Queensuite documents
    "049ee3c9-b504-4e2d-9e7e-674e57d8e4ec", // Bangkok, Dartmoor, Hawke's Bay: QUESTITEM Faulty studio microphone
    "063b6f49-3761-4aa5-93d5-96e2d5f3f8bc", // Mendoza: Llama Key (Boat)
    "06af455f-2186-436f-a70d-5ad060bb986e", // New York: Raccoon HardDrive Hipster
    "06c7d38a-da31-45ce-b22d-1f05d491b549", // Berlin: Fox OwnersBook
    "070eb7ed-15ad-4566-8caf-8583d3e34fae", // New York: TerminationLetter
    "072fea5b-5664-4045-8ed3-bd4646c0b063", // Berlin: QuestItem Ambrosia LoveLetter
    "075b4d94-debb-44cf-b12b-5bfb3deddbd1", // Haven Island: Opulent Stingray Key Staff Area
    "077a5a44-f387-410e-bf23-7ba70ae31c37", // Keycard (FX Truck)
    "07e32db3-c369-4712-81dd-99245b0c9408", // Miami: Key (Boat Rental)
    "07e878f8-d245-4cad-a3c2-34bbbd9aecb8", // Marrakesh: Keycard (Embassy)
    "0829fd47-3fef-4a69-bf82-a11780828363", // QuestItem Wolverine TheEtherSerum 02
    "09badac0-685a-4bc1-ba57-2a88b9e02187", // Marrakesh: Marrakech ExitKey ArmyTruck
    "09c53c08-7ad6-4d2a-98a0-a007604c5649", // Hokkaido: Keycard Bellini Hospital Wing
    "0b52a400-c248-42cd-925a-abb33be6ef94", // Keycard (Mansion Lab)
    "0c3c1e88-ca1b-42ae-9128-064b735b0eec", // Marrakesh: Questitem Strandberg s safe combination
    "0c8631eb-e914-4f7a-921b-21dfaaa3e094", // Ambrose Island: QuestItem Grog VoodooDollPamphlet
    "0f27950f-7bbe-4923-b0ad-2953774ad7d2", // Miami Key EvidenceLocker
    "0f901c2c-3bcc-42f8-abc0-1f9b81fcd72f", // Ambrose Island, Bangkok, Chongqing: Melee CigarBox
    "10a9e4e4-37ce-4de8-85ba-440a9b1e35c3", // Key (Opulent Safe)
    "10eabf03-0e75-42c9-b43c-28e058bd0742", // New York: Key Raccoon Deposit1
    "12784412-8695-48aa-804b-87711d13b189", // Isle of Sgail: Key (The Island Castle Gallery)
    "133e105a-336b-4013-b8df-023a69e71494", // Isle of Sgail: IntelItem TheIsland Gift List
    "137b5482-42b4-40dd-a383-ee9730702756", // New York: Key Raccoon DepositMaster
    "1448462c-f9db-40ac-9465-28bafb918a89", // Ambrose Island: Grog Target Hut A Key
    "144cf1f3-37a4-41c3-b27b-d503b0e915ee", // Dartmoor: QuestItem Bramble Handwritten Note
    "1555740e-a666-466a-8aaa-348efa721214", // Miami: HenchmanNote
    "15653552-ae76-4a41-87cc-48e6e3f7bfec", // New York: Joint (Colorado)
    "15ed7b8d-2c93-4570-ae82-5d0631290781", // Santa Fortuna: IntelItem Colombia Brochure CementMixer
    "1629bbf0-f5ae-4e1b-9557-8b1a04f04a3d", // Ambrose Island: QuestItem Grog FakeDiamondRing
    "16d11a6d-8431-4313-8e19-3a5902d87ab0", // USB Archetype
    "16fed0f0-c039-40dd-82ee-8d364d4643b8", // Santa Fortuna: Key (Colombia Hostel Master)
    "17b8687c-a49f-439d-9d22-25ba0f000250", // Keycard Bangkok 2A WingB NoAR
    "17c8b3e5-6cd7-46ed-bc00-6f1f3e803e31", // Ambrose Island: Dugong Dungeon Cell Key
    "185121e3-a89b-43b8-9e4f-d9b5e246742b", // Payphone Manual
    "18c82be2-b1dc-4a6f-8026-185f1fee42d9", // Ambrose Island: QuestItem Grog LookingGlassPartA
    "194dd5cc-d53a-4b6c-b6b4-ef9430c7198f", // Chongqing: QuestItem Rat RelaxSetupManual
    "1a6defc1-d01c-4966-bf11-819e806d3103", // Santa Fortuna: Colombia Questitem Adhesive
    "1adc574e-e534-4f88-86f6-c945cc46c83f", // Hawke's Bay: (Questitem) Militia Intel A
    "1b207ef0-8d7f-431f-a7cc-1fef2940285b", // Santa Fortuna: Questitem Vanisher s safe combination
    "1b790ff4-205b-4abf-b9bf-611a792e304a", // GrogTreasureMapPartB
    "1c3dfcb0-d8d8-4b81-8fca-8ccf1efe5945", // Isle of Sgail: Key (The Island Castle Master)
    "1cdbddb4-9cc3-4ca2-a7fa-84dabb60f2f3", // Mendoza: Keycard LLAMA SECURITY
    "1dd9da04-3d05-4ea7-a6be-25214c2471c6", // Ambrose Island: Intelitem Dugong AgentDiary02
    "1e02f373-d6c8-4dfe-9d82-845f4ecd50d3", // Detonator Makeshift Explosive
    "1eced699-6063-4d3e-b5cb-9ccb244d8cd2", // The Last Word PDA
    "1ff0fb98-2676-46cf-913e-9e94e03c8d28", // Dartmoor: QuestItem Bulldog GreenhouseKeychain
    "2028f7f7-01eb-40fb-9896-b90ab1b35ed1", // IntelItem Colombia Notes DrugExperiment
    "20522ae0-9337-4900-aa6a-560c116c88d9", // Mumbai: Prop Key Mumbai TrainYard
    "20a3e85b-ca11-473b-b84c-9177ecf71e10", // Dartmoor: QuestItem Bulldog SuicideLetter
    "20da11a8-7e4a-4f5a-a08e-53d50492932a", // Isle of Sgail: Questitem TheIsland Safe Combination
    "21e09508-237d-400c-8895-d1e71852a445", // Dartmoor: QuestItem Bulldog BankToken BottomHalf
    "21f43ca3-1daa-46f8-ace9-423095332479", // Keycard Wolverine Lab Red
    "22347848-5d3e-44d4-a901-8e02580af3b4", // Ambrose Island: Intelitem Dugong CigarThiefNote
    "223f5eb5-7aa7-41f0-ad88-f4f1e979e795", // Dartmoor: QuestItem Bulldog SafeReceipt
    "22f8ffdb-073d-48a1-abb9-13075800008e", // Sapienza: QuestItem Italy DNAVirus Francesca
    "2320cbe5-0cfb-4e99-9155-7ec1fe17fc39", // Santa Fortuna: Key (Colombia Bar Basement)
    "24a52263-f68f-4fdf-9c3c-8eac5c491cb0", // Keycard (Bianchi s Lab)
    "24ceb038-f4eb-4e2b-a5f8-93fa55df1869", // Dubai: Golden Gecko Janitor key
    "257c1340-68bd-4646-ae49-720e90b29bb5", // Ambrose Island: QuestItem Grog DeadParrot
    "25c679ba-4513-4620-af89-0a0a8310ba28", // Isle of Sgail: IntelItem TheIsland Conclave Contract
    "26b3ea4b-c626-4d76-b164-b3509cccf0ff", // Chongqing: QuestItem Rat AccessCodeTier3
    "27f09df0-93ac-4222-a546-f60d7af8b5f6", // Sapienza: Key (Cultist Apartment)
    "284b1ebd-7c91-47de-bd04-a79a9d615d79", // Santa Fortuna: ntelItem Colombia Hostel Checkin Details
    "2859db35-3805-49b7-9129-07da1309930c", // Miami: Keycard Miami DerekMcinnisID
    "28b26b5e-9599-4444-bc06-e4f6496dae5f", // Miami: Questitem Evidence Locker Combination
    "299d0a44-3453-489f-8ca0-b9abe523d1d1", // Dartmoor: Key Ancestral ButlersOffice
    "2a7e77e5-62f2-4f21-83f7-cd4e96adf683", // Mendoza: Gadget Scrapbook
    "2ac5fa04-e4b0-441e-9902-23680325bba4", // Santa Fortuna: Key (Colombia pharmacy)
    "2ad76caf-8af3-44b1-904b-fd99b23550f1", // Paris: Key (Palace Master)
    "2bf73141-2381-446f-bf02-a6d6c968d049", // Isle of Sgail: IntelItem TheIsland Initiate02 Invite
    "2c73eb46-eafc-42a2-8288-e187a0641fc7", // Pilsner phone
    "2cac278e-49a1-47d7-893e-ecc98f35a739", // Bangkok, Paris, Santa Fortuna: Exit Key (Speedboat)
    "2ccc8414-8065-4604-8ea7-fb116f144f43", // Ambrose Island: Intelitem Dugong Akka Farah Photograph
    "2cff2cd2-a2a6-4b6c-a0d3-ad010f0cf821", // Marrakesh: Key (Courtyard)
    "2df10c6c-7ac5-4fe3-9971-946083401d28", // New York: Vodka Bottle Raccoon
    "2e2faf31-f7f5-454d-8dd3-9f560a352e85", // Mumbai: Kashmirians Laptop Dongle
    "2edbb1c7-fbcc-4e07-9dd2-ddb6a21518bb", // Mendoza, Mumbai: KashmirianNoteDawood
    "2eff1334-5b75-44bb-8583-4119666f8914", // Ambrose Island: QuestItem Grog Hankerchief
    "2f184a22-f03b-4e06-97bf-38a747375760", // New York: Raccoon HardDrive Elegant
    "2f572a07-5454-4a7f-a7fe-c868d7b15d6e", // Isle of Sgail: IntelItem TheIsland Janus Journal
    "2f84d7c2-50c7-4ef0-8cf7-eca52f385314", // Mumbai: Prop Key Mumbai TailorsShop
    "3002e799-4ca9-42dc-99c1-9cb36ee2ad1f", // Miami: DerekNotebookC
    "3049a14b-c82f-487c-8317-ee252cea807e", // Santa Fortuna: Key (Colombia delgado sport car exit)
    "311e3093-49ad-4244-8070-a69148df4d6f", // Miami: Keycard Miami AndroidTarget02
    "32afbfc0-f55d-48b9-913b-a3865659ca51", // Mendoza: JockeyClub Business Card
    "32b39cc0-d0e3-4301-bda6-a4e4cf198028", // Ambrose Island: Keycard Dugong McGuffin B
    "32f6c388-4cda-46c7-8e45-f9b14c338a2a", // Ambrose Island: QuestItem Grog CowboyHat
    "335e3684-a323-447d-856c-fc734bf2c2a0", // Santa Fortuna: IntelItem Colombia Recipe Cocaine Souvenir
    "3452ccd6-705f-4d5f-9753-5b67c937c26c", // Key (Colombia Hostel Room1C)
    "34a452a4-5187-4027-8d2b-17967d49477a", // Isle of Sgail: IntelItem TheIsland Membership Booklet
    "350949dd-941e-4c7f-b785-bd4f4f136229", // Sapienza: Key (Town Hall)
    "362ceb48-a540-4472-8fbf-dfeaf7ecd9c4", // Questitem stemcell transfusion manual
    "3633e590-8730-47a5-9056-bef02cc18763", // Isle of Sgail: IntelItem TheIsland Constant Intel
    "364b4c68-f429-4555-a689-6bbf7a888cc6", // Archetype Keycard
    "366ea526-0f3e-41c3-8cb9-5d7b985ccf00", // Dubai: Keycard Gecko ATMKeycard
    "36b7e37b-e264-4ad6-9214-1460a9bd3712", // Isle of Sgail: Keycard (The Island Penthouse)
    "36c6c080-7666-437a-816f-bc81f7955ab9", // Isle of Sgail: IntelItem TheIsland Initiate03 Invite
    "3733fd70-5170-4593-b88e-8979ff2e49b1", // Berlin: Key (Staff Area)
    "37d8b35c-13d9-4be1-b158-58bf6f10319e", // TreasureMapComplete ArcticThyme
    "38c3fd4b-061c-432a-9f2e-80ad073d9e79", // Isle of Sgail: IntelItem TheIsland Dagger Acquisition Note
    "393b9b8f-b2b9-41ec-aab4-65972792b1da", // Dartmoor: Key Ancestral Boat
    "39666cab-f6cc-4bb2-8e21-39e0b3eab91c", // Bangkok: Vodka Bottle (ZIKA)
    "396854d7-23ff-4678-a529-e826fc02512d", // Sapienza: Pyro remote
    "39fafc6d-bc11-4087-91ec-6ae251ac7a93", // Isle of Sgail: Key (The Island Castle Ramparts)
    "3af821ed-fae9-4f1a-b2f5-f99623cfc3b7", // Miami: DerekNotebookB
    "3c63ccf1-9314-4d56-9334-681ab4984c8e", // Whittleton Creek: Constant Photography
    "3cba174c-0516-4764-a15d-86c2a6118aba", // Mumbai: Paint Tube
    "3ce879c3-e39e-4e8f-92e7-aceee877978a", // Ambrose Island: Dugong Hostage Hut Key
    "3daa1e8a-5d5a-4f08-b9d5-982b6fd678aa", // Santa Fortuna: Key (Colombia Martinez Office)
    "3dfdc929-2e01-4a88-ade5-c07a0962695c", // Whittleton Creek: Cassidy Video Tape
    "3e4119d2-bd5a-485b-a9e2-084fbfba323c", // Dartmoor: QuestItem Bulldog BankToken TopHalf
    "3f6688ca-c7c5-4436-9f1c-a561fee90bea", // Hawke's Bay: Key (Almas House)
    "3fd2300d-c103-4776-b9b2-80446ed7dc89", // Mumbai: Tailor Request
    "40ca5884-ce1b-4590-a211-e96319cfdd5c", // Berlin: QuestItem Fox ClubFlyer
    "40cf81f3-ea06-40b3-bcc9-335a1eb42944", // Santa Fortuna: Key (Colombia Engineer Hut)
    "40ef4d5b-88a2-4d09-bd24-b52215331b6f", // ICA Facility: Kremlin Note
    "4230e980-b4d2-4b6c-ae94-ce1b8b1c524f", // Hippy Passport
    "428fb928-2ac4-4407-a894-7bbb9bc9d756", // Chongqing: QuestItem Rat FormP41
    "431b420b-28ca-468b-b4b9-e0774bbeeea0", // Hawke's Bay: Key (House New Zealand)
    "434eb73c-bdd4-47ed-b1d6-57acc4efc3f7", // Dartmoor, Hokkaido, Whittleton Creek: Pack of cigarettes
    "43acf4d1-fd48-4fd9-9e6b-3e4344e3a3b9", // Whittleton Creek: Janus Memoir
    "43c4e26e-d9cf-49c8-875c-56e1e3f2b55b", // Ambrose Island: QuestItem Grog BloodyRag
    "43ed4765-b08c-4d79-a7b6-98f74f7f3420", // Santa Fortuna: IntelItem Colombia Manifest Helicopter
    "450e7749-195e-461a-8f02-e6e792725270", // Isle of Sgail: IntelItem TheIsland Electrical Safety Test Report
    "45c0ccfe-1ac3-4747-9571-fe7588fe6971", // Ambrose Island, Bangkok, Berlin: QuestItem Sugar
    "45eca571-4ffe-4ef7-9f0f-d8ebcfa9d156", // Berlin: QuestItem Fox Token
    "4622b009-b247-497a-9abb-47c4d2487460", // Paris: French Martini Key (Safe)
    "46565e1c-8fd8-42d2-bca1-7ec1892b23c6", // Marrakesh: Marrakech ExitKey DeliveryTruck
    "4678f49b-3332-4db1-ac82-077f99b8243d", // Berlin: QuestItem Fox PhoneStickers
    "47b73874-cb09-4b67-820b-b72cec27d8cd", // Colorado: Watch Blueprint
    "484883e7-41ae-4ccd-adda-0d01596dece0", // Santa Fortuna: Keycard (Colombia Caves)
    "48b4bea9-8c1f-43f8-9406-568b590c853a", // New York: Keycard Raccoon SecurityKeycard
    "48ba11b2-cfb3-4f1b-8e44-0902bdfd6f48", // Miami: Keycard Miami FloridamanID
    "48f0f3c6-da62-4f49-a17a-f6096fd951b4", // Paris, Santa Fortuna: Phone Helmut
    "49a75181-0d19-4f95-bfa9-76e12e1db2b0", // Art Replica
    "49a92229-29ed-46d3-b4e0-cfedbac846ec", // Berlin: Ambrosia Rose
    "49b7f3df-d05f-4fbb-b4ab-6279d330bfb4", // Haven Island: Opulent Stingray Key Hut1
    "49c5edfa-bd1c-4914-8368-bac3b65becf1", // Colorado: Bergs Drugs
    "4a1adf8c-596b-4515-90a5-b4632d193a98", // Sapienza: Phone Bootycall
    "4af81c18-f5d7-4ecb-bfb5-9ebbbfb89a73", // New York: Key Raccoon CEO
    "4ba8a6c6-1078-4fb5-97c7-c662097e9b5c", // Dartmoor: (Filur) QuestItem CultToothball
    "4c1077d1-721a-44c1-aec6-1c138cc2db23", // Miami: Miami Key FoodVendor
    "4c4bde86-fef5-49f4-87a7-81e8dcacb55d", // Hokkaido: Bellini mirror maze key
    "4de6fbdf-267b-4f9b-b553-55fbed9b602d", // Melee Grog RiggedGunpowder
    "4e30a2fd-0009-4086-8fe7-8dddad418287", // Ambrose Island: Keycard Dugong McGuffin A
    "4f81682f-ab04-4336-9764-a12a3bd0a6f3", // Dartmoor: Filur USB Dongle
    "4ffc99ab-ac92-429f-bbb9-802ecf4b3c6c", // Sapienza: Key (Toilet Door)
    "5038e916-b255-460f-b473-07b26f8e52a9", // Colorado: Detonator Tablet
    "509fdff0-d4ad-47e1-8403-cd3b37d2d1d2", // Ambrose Island: Intelitem Dugong MessageInABottle
    "50a25307-8042-4b5c-b1d4-7f1d3e501fbb", // Dubai: Golden Gecko Security key
    "5118453e-eb21-47cd-993c-f2b12e368806", // Mumbai: Prop Key Mumbai BarberShop
    "52999dd0-fdae-4679-ac57-62d483f9d6c7", // Santa Fortuna: Key (Colombia Shaman Hut)
    "52d836f8-a3a2-4776-8bf9-0c3978671abc", // Haven Island: TreasureMapComplete
    "52dc67a3-c6c0-41f7-a8b8-e6490f198e65", // Isle of Sgail: IntelItem TheIsland Wake Schedule
    "532706ef-d76d-403f-a2bf-d5ba60a244a6", // New York: ITNote
    "53f3fdda-86c4-437e-ab24-96bca078201b", // Miami: Keycard Miami Sambuca TimothyYu ID
    "544a2826-23d1-4e4e-86d5-b3301f2d032a", // Miami: Key (Metal Cabinet Generic)
    "5577a315-8cf3-44c1-88f0-a11df8ede11b", // Santa Fortuna: Keycard (Colombia Botany Lab)
    "56829d01-73e6-4248-a771-ecfd9e9dcce6", // Mendoza: QuestItem Llama Invitation
    "57276107-3a07-4634-838f-1a5163aad916", // Miami: SabotageFailNote
    "57356ad9-04cf-49a9-8965-232e602e400e", // QuestItem Colombia Statue Ceremony Schedule
    "5761d4f2-ee0d-4b8f-8df4-dfd7bda23a24", // Hokkaido ExitKey SnowMobile
    "579b1178-b1ac-4ba4-907a-627d072914ea", // Haven Island: Opulent Stingray Key Underground Locker
    "583d2994-7db5-44f1-bd73-d9706577d756", // Isle of Sgail: Key (The Island Constants Tower)
    "584d3e2e-a278-4cfa-9d8d-f8777d3f46f2", // Berlin: Keycard (High Security)
    "592dfc11-1018-4b5d-87c2-7e0df1dbeaa5", // Key (Bosco s Trailer)
    "5a2e715b-d13b-4c1e-8ce5-994415215160", // Mumbai: BadScript
    "5a784510-e460-4d00-ba61-716059856d4d", // Mercer Pickup Random Large
    "5ad2ea8f-d21a-4432-a891-25fcea11fd83", // Miami: Keycard Miami SierraKnoxID
    "5afc47f4-df09-435c-ae62-6a30ae42581f", // Phone BoscosAgent
    "5b6d8018-38b1-4ebc-9ade-a86926331d18", // Ambrose Island: Dugong Militia Boat Exit Key
    "5b81c491-5a77-4cb9-ab18-fffc4017f044", // Berlin: QuestItem Fox DeliveryNote
    "5bbf79a5-5a77-4b41-b154-0768e6bae6bf", // New York: Key Raccoon Deposit3
    "5d6501e0-4e35-432e-9243-e3df6c5ddbd0", // Hokkaido: RFID Masterchip (Hokkaido)
    "5d8c4c25-8aed-4ea8-9d13-5fdea4373e7c", // Sapienza: Questitem Silvio Medical Journal
    "5e0c3c5f-9e20-46e0-b35d-0eed6d560867", // Ambrose Island: Melee Grog RumBottle
    "5e180768-d425-4de1-8760-dfd7cf712683", // Mumbai: Prop Key Mumbai Chawl
    "5fd2fa85-750c-41c1-86e7-bcfd0fa1f556", // QuestItem Grog Tooth
    "5fddb631-dbe8-4968-a211-065a19fc5af5", // QuestItem Grog SkeletonHand
    "601e72ee-7d29-4f6d-86a9-72026efe9cd4", // Paris: Invitation FashionShow
    "605f66ae-e2e0-4e48-9438-93fa03adcedf", // Marrakesh: Marrakesh Key MaintenanceRoom
    "60d52a6a-13c9-4cab-91f5-1b1b33af1f1a", // Dartmoor: QuestItem Bulldog HalfBurntDiary
    "6165a878-6f4d-4ba7-8c59-04eea99f2ef7", // Isle of Sgail: Key (The Island Boathouse)
    "6410cb8e-c8be-47d6-ad88-8c181c4a3183", // QuestItem ExplosiveCompound
    "64bd4793-957e-489a-8189-9db8341753ae", // Carpathian Mountains: Key Wolverine (Lab Storage Cart)
    "64e95f20-0422-4432-ac5d-c1c9867e0a82", // New York: Key Raccoon Deposit4
    "6526cae3-e7e0-4977-8004-f3400201c29e", // Key (Militia Master)
    "66087e33-70fe-4358-894e-f79f5d016af6", // Haven Island: Opulent Stingray Key Hut4
    "6615e074-9017-46a8-b8a7-9af70346a7b3", // Colorado: Key (Basement)
    "66456071-ecb0-43df-a764-2936d779ddff", // Isle of Sgail: IntelItem TheIsland Photo of Serena and Blake
    "6659df4c-0a18-4eff-8b0e-a087384e1ebc", // Sapienza: Bosco Car Key
    "66632ec7-5782-4189-8568-59b7e95fffe3", // Marrakesh: Key (Negroni Snail Key)
    "678cd6bf-5daa-46d4-9962-6c7ddd9c2720", // Berlin: Burn Phone Fox
    "688468df-4eff-4204-8f70-addd7f927250", // Miami: Carkey remote
    "68ec34da-3ac5-4a66-8de3-d3ce00dc154b", // Miami: Miami ParkingTicket
    "6975834b-f1eb-470d-a8bd-2c419da99ab6", // Key (Assistant Apartment)
    "69a0f24a-7844-495c-9592-0dadfc1181bf", // Questitem neurochip manual
    "69f843a8-320d-47cf-ac96-e9ebba06415f", // Bangkok: Keycard Bangkok SkeletonKey
    "6a581664-f1e6-4560-8b25-ab2bf17042ed", // Hokkaido: QuestItem Hokkaido Bellini TechniciansNote
    "6a7470fc-46e3-4e0d-aabc-3a1a147114b9", // Chongqing: NPC Umbrella Black
    "6b2b96ec-c364-4972-81b6-484c3f80ec3f", // Santa Fortuna: IntelItem Colombia Notes Hippo Behaviour
    "6bcea227-a183-4c70-b98a-31a4ff4e6697", // Key (The Island Basement Stairs)
    "6cae7694-0a60-4a13-ab3e-63624004185e", // Paris: Bodyguard Phone
    "6d2bfbdb-9d5d-41b1-9074-270086ba917c", // Sapienza: Key (Oldtown House)
    "6df18703-e7ee-4bd2-be68-9841745e7c05", // New York: Scrambler
    "6e75bc53-9aa6-4f44-a287-3b7dca80e8f5", // Santa Fortuna: IntelItem Colombia Report New Drug
    "6fa9eb8b-556e-41e5-b285-4acd314cc63a", // Santa Fortuna: Key (Rafflesia Interrogation Room)
    "70380111-10f5-475e-8e3e-c4a07e930b59", // Movieset Blank Ammo
    "703f312e-6dc8-4799-b6c0-5a1d1b9a38b5", // IntelItem TheIsland Serenas Memo
    "710b2a8e-b2cb-4471-aaaf-f9ed186b367e", // EG Tutorial01 Pickup
    "714d190e-8284-4b92-b6b4-211dea1e8cc2", // Haven Island: Opulent Stingray Key Villa
    "71512bd7-e2e2-4e7a-b95e-7b8677bc6f1f", // Keycard Bangkok Baiju WingA RightGuestRoom
    "716b351a-1e2e-4b12-b405-b030763f301e", // Sapienza: Key (ICA safehouse)
    "73928800-b41a-45f6-bbfb-9a72b7b88f98", // Ambrose Island: QuestItem Grog PirateFlag
    "73b2e2d3-4ec3-4d69-8cf1-fcc9f1a2155f", // Mendoza: QuestItem Llama LawerFiles
    "75323d28-492d-4952-9fcf-a0eff943695c", // Colorado: Key (Berg s Garage)
    "758d95ed-e9d2-4252-8848-ae17f572ccac", // Invitation EventPassNormal
    "7597e4c5-aeed-40da-9641-987e39089157", // Marrakesh: Marrakech Key Members Club
    "75e9ccad-3f9a-4c19-bba6-b00ea5cb9e8b", // Miami: Keycard Miami Sambuca MarkFaba ID
    "75f4b3ab-04a3-474e-95bd-9d8d5b95c77b", // Dubai: Questitem Gecko WelcomePamphlet
    "763bf848-a446-45b3-a737-f6e4f9a71c1f", // Santa Fortuna: Key (Colombia Mansion Gate)
    "7793dd40-c154-4831-8b93-6864e2ba9db2", // Mumbai: Key (Hideout)
    "77947d1b-7dcb-4da6-8cfc-b8f2b3e0f740", // Ambrose Island: Dugong Pirate Area Key
    "77db8e3a-65f5-4eb9-8652-96c2f805f770", // Key Wolverine (Container)
    "77df77e4-8906-467e-8f99-64b2d6f3efda", // Haven Island: Opulent Stingray Key 47sHut
    "77ec0604-4e35-4c9b-ab72-5512ed44942b", // Questitem gama pamphlet
    "786c44c2-c853-417d-9054-2cbd781d865c", // Questitem The Island Olivia Hack USB
    "78adb05a-9593-4575-ac39-e4defb78d4ce", // Miami: Keycard Miami FlamingoID
    "796fe552-210e-451f-8069-2cabf5c6b119", // Chongqing: Questitem Rat TabletMemo
    "79dfc8ee-743e-41b9-b18b-d450c363d80d", // QuestItem Bulldog PoisonDosageTable
    "79fc044c-e3cc-4f92-8402-394a1699d4c3", // Whittleton Creek: Janus Letter
    "7a102803-4bef-49c5-9c23-98eec2ff4681", // Mumbai: MaelstromVoiceRecording
    "7a6ff0e6-3783-414f-bfb8-b4e6fc52491b", // Hokkaido: QuestItem Hokkaido Bellini Notebook
    "7ac0673b-8c73-440f-b956-648354b1e4ed", // Hokkaido: QuestItem Hokkaido Bellini Photo B
    "7b00ac5f-f337-4986-9190-b14c73ab4796", // Ambrose Island: Intelitem Dugong HSU Lance Photograph
    "7cd53fc0-74ca-49bb-a4ff-3d5abadd5faf", // GrogTreasureMapPartC
    "7cfd02ab-c43f-4dad-9d7e-45d132b8818d", // Burn Phone Business
    "7d151c3e-71e6-43f1-9a8f-f5dc94437523", // Santa Fortuna: Key (Franco s hut)
    "7da33d6f-975d-4d07-a646-d2650db4524c", // Questitem Azalea Tier1GuardNote
    "7e75c4bc-baac-4abf-b4b7-5af1e04d9668", // Berlin: QuestItem Fox TechniciansNote2
    "80b8f4f8-c4ce-4367-99d4-9c7ffe219393", // Ambrose Island: Dugong Cove Boat Exit Key
    "81a0d3ac-d109-40d5-b850-12c8a4c00e9e", // IntelItem TheIsland Memo From Zoe
    "8238344e-2a93-4df1-9d70-80f557dcaa1c", // Questitem Azalea Tier2GuardNote
    "835d1812-45ab-4289-a5a3-87122720c086", // Dartmoor: QuestItem Bulldog FloorPlan
    "83ada5b1-dc4f-44c5-8f85-aea267a75bd7", // Haven Island, Miami: Key (Medical Cabinet)
    "83f4fb3f-f8f4-47dd-94e6-1f46827f8d28", // QUESTITEM Colorado Limo documents
    "8432b032-83ab-48e7-aa19-fc4defe7fd2c", // Hawke's Bay: Key (Basement Shamrock)
    "845fa102-0780-4693-a762-2be65af8f4be", // Phone Archetype
    "8584ef38-6b20-4900-81d0-edaa7f685b4c", // Miami: Keycard Miami TedMendezID
    "85d5b66f-ce1d-4b73-acac-3df182496bb6", // 
    "860ce266-8eba-407b-bdf2-249c246d097c", // Mendoza: Llama Key (Villa)
    "867c7926-2af7-49a4-a4c1-5aa5722eaae9", // Dartmoor: QuestItem Bulldog AbdicationLetter
    "87c432f1-094c-4891-86a7-775209ba6ba6", // Questitem The Island Kill Switch USB
    "88216959-d619-41db-a3fe-30381aa977e6", // Miami: Questitem Pitstop Procedure Document
    "88a02bfd-ee50-4d83-8a37-b4eba5e88cb3", // Marrakesh: Key (Shop)
    "89b0ab1a-925a-4000-9317-71d0d3a85701", // Haven Island: Key Opulent Greentini PropaneLocker
    "8a4de55f-561a-48e4-9a1c-dfb81344bac7", // Mendoza: Llama Key (Workers)
    "8b211b88-4e36-436b-bf17-df0cd586d49a", // Santa Fortuna, Sapienza: Italy ExitKey StaffCar
    "8bcefbd0-316f-4ede-b7c5-dbb499648cc6", // Mendoza: QuestItem Llama PumpBlueprints
    "8c634075-39ff-4291-bdab-6db3ebbf6c9a", // Miami: Keycard (Pit Building)
    "8d0bf1d3-d405-4f96-9cd1-d6f3955b6d60", // Mumbai: Key (Laundry Office)
    "8d21a3fa-784c-4cb6-9172-b9e90f3920c4", // Paris: Keycard (Secure Attic Room)
    "8d78ec1b-d1c5-4958-a111-a3b0c92fa7cd", // Isle of Sgail: IntelItem TheIsland Hydraulic Safety Report
    "8dddfd9d-dd95-4752-a668-e32794d09f75", // Isle of Sgail: IntelItem TheIsland Janus and Constant Photograph
    "8de2b288-489b-4778-af8c-f6b3e6f84413", // Marrakesh: Negroni PDA
    "8e8db61c-2fef-4e11-9af6-5edd705f5569", // Questitem Azalea BlockGuardNote
    "8ec997e1-4500-4703-a811-c32207dbb154", // Isle of Sgail: IntelItem TheIsland Effigy Design Drawings
    "8f77f040-4bce-45b6-ac37-a3816a861558", // Mumbai: LetterFromTheMaelstrom
    "8fde44a9-18bc-4c6c-87ed-29bbf17eabed", // Miami: Miami SecurityDongle
    "8ffa3b1f-7989-4dbb-81db-2bdcbe0cc316", // Sapienza: Invitation TheLastWord BookReading
    "901a9dfa-5574-4016-a72b-7a7c2cc1f817", // Mumbai: ClotheSample Cerulean
    "904ead7a-eecc-41fe-9b96-fa703eef6724", // Santa Fortuna: Key (Colombia Shop)
    "91493547-bf42-41d6-8a1d-a4f812110719", // Berlin: QuestItem Fox TechniciansNote1
    "92685c54-259f-417f-89a0-95942e42a057", // Sapienza: Questitem BioLab Security Protocol
    "926f4484-7f95-470e-aed8-918a1e4d4bd3", // Santa Fortuna: Circuit Board
    "927ed0d3-830b-48fc-8754-8a8fc3fccb2b", // Sapienza: Grave Flowers
    "92c58490-d0b5-421f-803c-755ea7a6e1b0", // Berlin: Ambrosia Key (Safe)
    "92f650ae-0414-4d3a-86e9-0b8f0c0b839a", // Miami: Questitem Doctor s schedule
    "93a7d4ac-c8a8-433f-b7c4-267916a4f436", // Sapienza: QuestItem Francesca DNA Sample
    "943e683d-b163-486a-8c5e-8998a7e6e7c5", // Dartmoor: Key Ancestral Greenhouse
    "94b760f1-9732-41df-8f76-230989dff4e3", // Sapienza: Fireworks Remote Mamba
    "95333a12-05a3-4e34-9144-d7cec8bf8c40", // Dartmoor: QuestItem Filur Ring A
    "95e331a0-605f-40a2-9334-30ae1a3bc983", // New York: Key Raccoon Deposit2
    "96194976-c337-4d87-a32e-ca191ea43e60", // Whittleton Creek: Skunk Key Vholes House
    "963123fd-8a53-41b6-8950-335495b3f3af", // Ambrose Island: Colombia Lethal Poison Frog
    "968f4648-bbfc-4f03-bcc2-a75398d71af3", // Questitem patient journal b
    "9712eaaa-43b7-4327-bd04-7f731a08a3b3", // Paris: Camera Lens
    "97f976fe-2f6e-4539-b929-84d865653c75", // Colorado: Key (Rose s Room)
    "980a20ab-2786-4191-aaeb-1cba98460af8", // Detectives Phone
    "9877d2fb-9685-41e7-8812-2aecfce271b7", // Bangkok exit key tuk tuk
    "98b338ab-c1ea-40bb-8bfd-58064fd5ad3d", // Isle of Sgail: IntelItem TheIsland Entertainers Invite
    "98e8bc7e-b20b-49c3-a1b8-ebf26f5e1613", // Isle of Sgail: Questitem TheIsland Blake Phone
    "990892b5-c1d0-457c-9712-ac9204704551", // Ambrose Island: Dugong Village Master Key
    "9a6e25a8-59d0-472f-b4b0-c7119dee1cb9", // Ambrose Island: Intelitem Dugong Hippie Note
    "9a9a911b-c803-4ea7-a594-89795dec303d", // Ambrose Island: QuestItem Grog ParrotCanvas
    "9b6ca30f-f9ad-471d-867d-870316f36185", // Chongqing: QuestItem Rat AccessCodeTier2
    "9c07f7eb-ee06-4d55-8f9c-433ea29f51f4", // Isle of Sgail: Key (The Island Basement)
    "9c657d58-f3e0-4268-854f-790d60089a5e", // Ambrose Island: Dugong Submarine Exit Key
    "9e65427c-3925-4e35-b154-4e9fe420ef96", // Key (Colombia Engineer Hut)
    "9e9ca092-4a47-4bbf-9f9b-a06081f106c9", // Haven Island: QuestItem Opulent Greentini TourInvitation
    "9f0d143a-657c-4e8f-9f2b-3ab86dcd048b", // Letterbomb Remote Explosive
    "9f98bafe-e3e0-4753-96a1-d77bab212b94", // Burner Phone Courier
    "9fc2fad2-911d-4b44-aa21-9cd14212f7df", // FoldedNote
    "a1724fd8-cff4-4dd9-bf0a-e9558ef9ba9c", // Carpathian Mountains: Valve Yellow
    "a1828a07-3d0e-417b-b69c-c388237e59c5", // Whittleton Creek: Microfilm Skunk
    "a2a1e44c-cb87-47d7-a93c-90c6778dca2c", // Mumbai: ClotheSample Carmine
    "a318e8cc-9eb7-4669-ab14-d791e6c5df8c", // Ambrose Island: Dugong Cooks Key
    "a3ad7c0c-0a1d-4c4a-a4ca-8ec835bbdbcf", // Mumbai: Fan Manual
    "a40d4507-2af0-41a4-a4f4-b6d825e03426", // Bangkok: Bangkok Questitem Cake Figurehead
    "a4687b4a-b6e6-413d-b3ac-be850d7f5e07", // Haven Island: Stingray Reservation Gluten
    "a4c7e4a5-351f-4729-862b-8556a1166b3b", // Isle of Sgail: Keycard (The Island Ark)
    "a4f4bb22-735d-484f-bae3-4209b0cde6e0", // Miami: Poisonable EyeDrops
    "a52943f8-c602-418c-91bd-b5049329cfd8", // Isle of Sgail, Sapienza: Key (Sewer)
    "a61d0f7d-f4dc-4fe2-a5c3-b90c71206642", // Bangkok: Keycard Bangkok 2A WingB
    "a6c50cea-279f-4f30-ad11-88afa0a143b2", // Bangkok: Keycard Bangkok Baiju WingA Office
    "a6db8faa-59f1-4b8a-9477-7db050f521b9", // Archetype Key
    "a71761be-a826-4b4c-8e02-615a466b394d", // Whittleton Creek: Keycard (Vault)
    "a717aced-4f86-4fcd-9b5e-d669173ab9d1", // Sapienza: ICON Action Figure
    "a719b63b-7a5d-4cf3-abfd-2ef51deabcb2", // Colorado: Questitem Exposive Test Memo
    "a731ef5b-781a-438d-8e9b-5c5a5502b4f2", // Ambrose Island: QuestItem Grog Wig
    "a7afa677-83d0-4aba-82f4-78654de07ed2", // Mendoza, Mumbai: KashmirianNoteVanya
    "a7f468a1-fae6-48f0-aadf-cb4aa4ba044d", // Virus Vial
    "a8b92e77-3fa4-48f1-9284-c584064d8168", // Dubai: Keycard Gecko Server Room
    "a909c320-6105-47dc-b9b7-10981d6a4840", // Dartmoor: QuestItem Bulldog NoteFernsby
    "a9ac365d-41aa-4302-b9dc-22b1541c4c2e", // Chongqing: Wet Rat Arcade key
    "a9debd40-0840-4d44-a035-477295f3d001", // Sapienza: Key (Fuel case)
    "aa532e88-2430-432f-9818-ddb8ad80615e", // Berlin, Whittleton Creek: Insecticide (Sedative)
    "aa975a6b-e60a-47f1-8a5a-0bfc28284c6c", // Mendoza: Llama Key (YatesCar)
    "aae73613-fb7a-4d29-a55b-b949f7de0371", // Hawke's Bay: Sheep New Zealand Laptop Password Dongle
    "aae95819-189b-436e-9e99-13108a38c7b4", // Ambrose Island: QuestItem Grog DyingBreathJar
    "ab302531-d24a-4770-ae14-fd9ef40fb11b", // Sapienza: Biolab Password Dongle
    "ab75c320-cccd-4a2d-b28a-1e5fb2ee634f", // Ornate Hook
    "abba50a7-d87e-418a-aa36-fa9c3e915b6d", // Body Storage Area Key
    "ac1f44ac-0542-4e3e-9805-81ceeb499804", // Dubai, Hawke's Bay, Miami: Joint
    "ac77e98d-4ffa-4755-80fc-cd6e7adc63fb", // Hawke's Bay, Isle of Sgail, Mumbai: Expired Canned Bolognese (Sick)
    "ac849e49-f0b4-4d79-ac18-a52a050abe0e", // Sapienza: Key (Ruin Entrance)
    "ad1cd6d0-c2a8-497f-903d-78237e1d087e", // Haven Island: Opulent Stingray Keycard Underground
    "ad9a5915-f097-41e3-a149-5622d7bdf5e7", // QuestItem Wolverine TrainHistoricalReport 01
    "aef09ad0-b683-4b38-a17b-027f541f5e50", // Paris: FrenchMartini 5MillionChips
    "af40b2b8-2861-4e98-8e8f-c12314d4f04f", // Hokkaido: Stem Cells
    "af46fbf6-0957-4aea-9291-c485b46ce641", // EG Tutorial01 Pickup
    "b047ce37-432d-44a7-8af8-5b18e00dddeb", // Mumbai: Keycard (Mumbai Luxury)
    "b122dbe2-b25e-400a-adcc-105060f08bd7", // Key (Closet Storage)
    "b18f30b2-a51c-4f2b-bb23-345f3c0ba802", // Mumbai: Vanyas Diary
    "b23c6278-6d41-4f3a-923a-0d8b1ec8ee94", // Keycard Bangkok Baiju WingA Kitchen
    "b2a451bf-bdd2-4c94-84df-079fc1e09327", // Haven Island: Greentini CrawlSpace Key
    "b3027393-a09b-4b0a-b8b2-2d80db5e741b", // Isle of Sgail: IntelItem TheIsland Initiate01 Invite
    "b382df78-f5c8-4ce6-8c34-6349a3209f4b", // Ambrose Island: Intelitem Dugong AgentDiary01
    "b4093da7-f878-4dee-be47-fc9363549288", // Miami: Miami Speedboat key
    "b606adc6-e2bc-4282-a1ea-edf365d14a51", // Ambrose Island: QuestItem Grog LookingGlassPartB
    "b646c5a3-05d7-424c-8265-c542cd56c02a", // Sapienza: Questitem Silvio s safe combination
    "b6645ae3-96b6-4e4f-a664-491dc0860af5", // Isle of Sgail: IntelItem TheIsland Serenas Newspaper Clipping
    "b758d1ee-5fd0-4f40-8c2e-bd7aedff9fb7", // Haven Island: QuestItem Opulent Greentini Journalist Photo Proof
    "b7aae5c8-a1ca-49cf-a4c9-98207f3fdbc5", // Dubai: Questitem Gecko PartnersIntel
    "b81f3401-6dfe-48a6-b3f4-7b1720876377", // Isle of Sgail: Key (The Island Iron)
    "b89b1ee0-1605-42ab-b86c-0bf43a9b2e6e", // Santa Fortuna: Key (Colombia Cartel Lockup)
    "b9523cda-afc4-4be5-af46-de5e49e61ebf", // Dubai: Golden Gecko Locker Key
    "b95ef647-464c-4d63-ac25-9c621efda4a2", // Haven Island: Opulent Stingray Key Speedboat
    "ba907f07-49e3-4dcd-86d2-687ed34cc5ac", // Colorado: Key (Perimeter Gate)
    "ba9a6580-e7b9-4210-ab72-4a0d5a9329c0", // Chongqing, Mendoza: QuestItem Rat AccessCodeTier1
    "baa74608-a54f-4c4e-8cff-335c08459e09", // Marrakesh: Detonator Letterbomb
    "badffd2b-bd90-4934-82ad-a3545318ddf2", // New York: Keycard Raccoon VaultKeycard
    "bb76cd00-b20b-4072-8743-75fc7433f61e", // EG Tutorial01 Pickup
    "bbff28a3-24d9-427e-b0ad-3ae1c363ab1e", // Chongqing: NPC Umbrella
    "bc1db1a0-d47a-47f7-aaa0-e38f84df7876", // Santa Fortuna: Key (Colombia Drummer s House)
    "bc74add1-3593-4b51-b1a2-cb052edf96b6", // Dubai: Questitem Gecko TransferPapers
    "be0dfc77-f058-464c-acc4-a9d20525b37e", // Bangkok: Keycard Bangkok Baiju WingA LeftGuestRoom
    "be79f209-a9bf-4518-bbc2-681cb59670ea", // Hokkaido ExitKey Helicopter
    "bf937680-9b07-4328-8c3e-49b87d043859", // Berlin: Key (Delivery Scooter)
    "bfa70926-a004-49fb-9a94-b3736e3032e8", // Dubai: QuestItem Golden RepairOrder
    "c064a980-8cab-4596-a1c4-a686865008cd", // Isle of Sgail: Key (The Island Armoury)
    "c093f026-fde9-4876-8e47-9499af150ab3", // Isle of Sgail: Keycard (The Island Office)
    "c1596d59-defc-44fc-92a7-9a5536fffd98", // 
    "c397c043-89c1-4acb-9657-17b2b7d4d599", // Mumbai: ClotheSample Sage
    "c483fda9-7bba-4cf2-b400-832943e8aa64", // Ambrose Island: Intelitem Dugong AgentDiary03
    "c50f7a57-9e72-4029-b6f5-5ca125ee44ed", // Hokkaido: USB Kill List
    "c52045f0-0cfe-4720-bf2e-93318c1dfcec", // Bangkok: Keycard Bangkok Baiju WingA Suite208
    "c53569c7-54c6-4925-84d9-aab2020987a5", // Mumbai: Beach House Key
    "c55f64a2-8c90-45f6-b05f-bacfb9bae652", // Mumbai, Sapienza: Abiatti Schedule
    "c5f4c612-8acc-47ca-b869-354b03a01ec6", // Marrakesh: Python BodyguardNote
    "c66e81cb-6239-47da-a85c-91e8bf97ce5f", // Bangkok: Keycard Bangkok Baiju WingA MasterBedroom
    "c683c344-5df8-408b-9c0a-3adf4217eb83", // Ambrose Island: Questitem Dugong ChefNote
    "c7bcb27e-f069-4e23-9b6f-aaefddb914ec", // Berlin: Fox Key (Medicine Cabinet)
    "c7e9808c-8ec9-4543-b8cb-f538d2ace0dd", // Carpathian Mountains: Key Wolverine (Cargo)
    "c8138ca9-1377-456c-a9ab-c6700f48bf8b", // ICA Facility: VrTutorial KeycardA
    "c8863c8e-1cc7-40bd-aa2a-bfcbbe6dedb3", // Whittleton Creek: Note for Real Estate Agent
    "c8a504a7-c018-4ea6-8625-09d2124ea47c", // Sapienza: Keycard (Mansion Entrance)
    "c9853309-e5cc-47ef-b819-b0a2a84d8802", // New York: RaccoonFiles
    "cb2f7477-5231-4804-9545-c511889a9ce3", // Hawke's Bay: Sheep Key Driveway Exit
    "cc0ec598-55cc-48ca-8bbd-205c51c31046", // Chongqing: Lambic Key PaddedCell
    "cc978ceb-74b0-47b4-9416-89b413d7e7cc", // Keycard Bangkok 1A WingA
    "cd7d331d-d81d-48df-a1e3-013131bfaf47", // Miami: Keycard Miami RobertKnoxID
    "ce67b55d-a0f2-4435-928d-4c7430e861f0", // Sapienza: Questitem Romantic Note
    "cee788c8-7874-4ea6-8bbe-3379c90a9d92", // Whittleton Creek: Batty s Door Note
    "cef6f51f-660a-4f8f-bcb4-340b698de7f5", // Carpathian Mountains: Keycard Wolverine Lab Blue
    "cf448616-a517-4e61-a957-9bef7f97cf1e", // Movieset Live Ammo
    "cf6d9c6f-38f6-4dd4-b7f7-6010d9e38ce2", // Hokkaido: Questitem yoga schedule
    "cf729fbc-404f-428a-bf5d-1b6ab39c16d0", // Isle of Sgail: Questitem Killswitch Detonator
    "d021f3bb-e818-4f68-b424-8e7b03d2b28e", // Whittleton Creek: Questitem Political Flyer
    "d02e8d42-8a47-4501-b870-f20802c340d8", // Bangkok: QuestItem Bangkok Baiju TournamentInvitation
    "d05f9d6a-eb2f-410e-81cd-e7318edefd22", // Hokkaido: Keycard Hokkaido Bellini WalkInFreezer
    "d09af9ed-ec14-48ab-b68e-9883bd65b7d4", // New York: Raccoon HardDrive Security
    "d0af3875-b0b5-4e51-b06e-980a1d94ea2a", // Mumbai: LaundryDocuments
    "d0d29d11-e408-427d-93bd-bb05b098f87f", // Dartmoor: Key Ancestral RebeccasRoom
    "d1175a69-f053-4a9c-9553-c84206739c51", // Colorado: Sean Rose Mask
    "d1bb0b56-c461-4478-86f8-5677a95d1095", // Dartmoor: QuestItem Bulldog MotherLetter
    "d228edb5-f412-4ca1-8a5b-e7b0467ca336", // New York: Key Raccoon MoneyTransport
    "d2b33b62-5be1-4230-aacc-647825581146", // Questitem medical ai manual
    "d2c67ad3-95eb-4a21-a9b1-0c986ab4c091", // Burner Phone Social
    "d34167f6-5171-411f-9d8f-c8dd10000e2a", // Art Real
    "d35f6360-967f-4067-9b8e-d87d94914aeb", // Santa Fortuna: Key (Colombia scooter exit)
    "d41bf28a-67bb-4ce9-980d-301237f7c272", // Whittleton Creek: Lawsuit Skunk
    "d47e2bc2-8f09-4a53-83d7-627c35e32ee9", // Miami: DerekNotebookA
    "d4ebb45e-f926-4da8-8b84-b3721e348554", // Mumbai: Prop Key Mumbai ChawlApartmentB
    "d55a6597-5857-4a26-8927-44d889946f62", // Dubai: Keycard Gecko Staff Area
    "d680af4d-e988-4c4a-a74f-9e713926826f", // Ambrose Island: QuestItem Grog SoupRecipe
    "d6967c56-94ff-4d90-b45b-aa6d1afa05f3", // Santa Fortuna: IntelItem Colombia Blueprint Submarine
    "d74be61f-d57a-4434-bec4-ecee6e02ce65", // Isle of Sgail: IntelItem TheIsland Master of Ceremonies Schedule
    "d8a39565-98d0-43ac-9791-772266e296d0", // Haven Island: Key Opulent Greentini Safe
    "d8d41818-73aa-4b60-ae62-c1fa042c7471", // Questitem Gecko SafeCodeNote
    "d9e35019-1bf3-4ad6-8016-5b62dbf5e2ab", // Dartmoor: Key Ancestral Hearse
    "da0891c0-f599-4581-808f-7f1527c8f97f", // Dubai: Questitem Gecko AssassinTargetPhoto
    "da6ae60b-092d-4ad9-aa3c-322c8cb21985", // Haven Island, Isle of Sgail, New York: TheIsland Commemorative Token Coin
    "da746498-bfa5-4904-af66-b9d3195e3e74", // Freelancer, Mendoza, New York: Mercer Pickup Small
    "daa20d0d-5da4-4ab0-9c7b-39bcee192241", // Ambrose Island, Berlin, Carpathian Mountains: Fuse Cell
    "dabe2d27-d2a0-47f1-adec-4a2f48e86b05", // Bangkok, Colorado, Hokkaido: Game Changer Safe
    "dccdef11-d43b-445e-b1f0-347b40954e95", // Colorado: Roses Diary
    "dd39c2cf-ddf7-452e-befa-88bff1db8e2f", // Bulldog Flowers
    "dd5027f3-edca-46da-802d-4674c3dddbda", // Santa Fortuna: IntelItem Colombia Memo Hippie
    "dd71d5fd-276e-4e57-9fa0-082e56146476", // Dartmoor: Key Ancestral Master
    "de030128-b3f3-4a20-91ce-4bc3592fdb86", // Berlin: Fox Key Snipertower
    "debe6b14-49bf-4008-94fb-96c847c1f8da", // Santa Fortuna: IntelItem Colombia Notes Accident Report
    "dec9b876-a4a6-4ae5-8094-f2e861bb1f82", // Santa Fortuna: IntelItem Colombia Photo Martinez and Hector
    "df2292af-c577-40c5-9d94-ae2c5bf03734", // Haven Island: QuestItem Opulent Greentini ConsoleDongle
    "df90606d-e294-4c77-8870-54ffdf0b6502", // GrogTreasureMapPartA
    "df943e93-a631-4a31-afd5-ac5887baafee", // IntelItem TheIsland Constants Laptop
    "df958ab2-aeeb-4e7f-ad84-33e7a294bfed", // EG Tutorial01 Pickup
    "e16c8928-25ad-47ef-8903-9c5fdf0fe9a3", // Santa Fortuna: IntelItem Colombia Safety Procedure Submarine
    "e284db0e-bb6e-4e8e-8f7c-a1aba17a1868", // Haven Island: Opulent Stingray Key Underground Cabinet
    "e3a34123-eadf-4267-92a3-ce9b3fca9248", // Hawke's Bay: (Questitem) Militia Intel A
    "e3b5ea05-9d49-4aff-afe8-9fccb579c610", // Haven Island: Opulent Stingray Key Hut3
    "e3c6d2b2-164c-4d3f-82e4-f0cdba62726d", // Marrakesh: WalkieTalkie Marrakesh
    "e3ced310-2c39-4a8f-9819-7d38325e73bd", // Chongqing: Questitem Rat RoyceTablet
    "e43af556-5862-4383-94f0-fb229cd352ca", // Dartmoor: Key Ancestral EmmaAndGregorysRoom
    "e492898b-f1db-4321-98a2-da0ee0eb0a44", // Bangkok: Keycard Bangkok Room206
    "e4dd3052-5e25-49ec-8a1e-826b1f320201", // Berlin: Fox Key (Motorcycle)
    "e56b86f9-dfcc-4525-8073-cb4042171c84", // Marrakesh: Key (Carpet Shop)
    "e59142e9-fd50-46d5-9a34-cb0852d086fc", // Hokkaido: Keycard (Hokkaido Freezer)
    "e5a9424b-4aba-4334-b2a6-24f569a9e0bc", // Bangkok: Keycard Bangkok 1B WingA
    "e5aba0db-3683-41a5-9f02-f8e7e92ce606", // Mumbai, Sapienza: Key (Mansion Masterkey)
    "e5f613f8-f6c7-4d48-9d0c-fe9036fb1938", // Sean Biometric Data
    "e65953cb-f954-4d21-9f11-52b454cac15e", // Ambrose Island, Haven Island, Isle of Sgail: QuestItem GunPowder Pouch
    "e678a5da-a2d2-4d82-96ff-e3de61510d18", // Ambrose Island: Dugong GPS Tracker
    "e74474e3-6d84-40b7-82a2-179388e863fc", // Miami: Miami ElectronicAccessDongle
    "e757a3de-a6f7-4604-8e6c-d8f94ccec833", // VIP Capsule Key
    "e7a4c4e1-6d42-4e0a-8047-af221c6fc0b3", // Sapienza: Key (Church Entrance)
    "e80b2d45-6c46-4f3d-8328-d24cd6251db4", // Pilsner Memory Stick
    "e8598aa2-e884-4941-8eac-c91e048054ad", // Ambrose Island: QuestItem Dugong EtherCorporationFlyer
    "e88e0a82-03f1-4172-8c5e-d0e8ecd7bc11", // Dartmoor: QuestItem Bulldog TokenLetter
    "e8c48a53-b39c-44fa-955e-dff5d597093c", // Paris: Ten Million Euro Poker Chip
    "e94bcd93-6bac-4132-bafd-25a103229b10", // Wine Reservation
    "ea02922a-b33f-492a-a4b9-07d1866d8db5", // Bangkok: Questitem Murder evidence memory stick
    "eba9e8f6-338a-4df6-8303-3c943f0f43f9", // Berlin: Fox Key (Staff Locker)
    "ec7d789b-63da-47eb-95fd-ecdbc1b5ba0c", // FrenchMartini 10MillionChips
    "ecbed591-3830-4496-a465-0dabc103e1a4", // Ambrose Island: QuestItem Grog LookingGlassPartC
    "ecca73ea-8fe4-4701-b0f9-52a2e787e8d7", // Rat Code Note
    "ed2317e3-b82a-4285-af9b-9a3040f181c1", // Dubai: Questitem Gecko AssassinTargetPhoto Taken
    "ed57345a-6882-40c4-ab98-b935c3e0eac0", // Hokkaido: Bellini mirror hub key
    "ed779b3c-712c-4e2b-aa30-22d7a3aa3422", // Santa Fortuna: Key (Colombia Construction Storage)
    "edaf30c5-4a44-4ae6-af9b-c3592665b1b2", // Mendoza: Llama Key (Basement)
    "edf74119-4e5e-4dad-8598-a0ee52188e40", // Hokkaido: QuestItem Hokkaido Bellini Photo A
    "ef0fa823-6135-4827-b9ae-6c0c48317b2b", // Ambrose Island: QuestItem Grog DiamondRing
    "ef12566c-80ff-41ac-b9e8-19cd43e7d420", // Marrakesh, Mumbai: Marrakech ExitKey EmbassyStaffCar
    "ef3ba32e-93bf-4858-8eb9-2576406b4946", // Chongqing, Dubai, Mendoza: NPC Carry Phone S03
    "efe40b4b-ab5c-4d49-929e-f64c36fe4a26", // Colorado: Colorado ExitKey QuadBike
    "f08fd103-a10f-47fa-9333-00d1e35db046", // Sapienza: Bosco Trailer key
    "f0b4c86a-7317-4580-9563-fe470bc0a514", // (Filur) Anti-Viral Serum Vial
    "f0dceb55-1e88-4fe4-a34c-6526c8734fb4", // Key Ancestral SafeKey
    "f105108f-6d28-4249-828f-978d63872f8e", // Santa Fortuna: IntelItem Colombia Notes Shaman
    "f15bdfe9-9811-435a-8c51-3d7aac703a5a", // Isle of Sgail: Questitem TheIsland KillswitchDocumentBlueprint
    "f3b93782-4088-44c4-973a-a878733d7b1c", // Dubai: Keycard Gecko F3
    "f3eb8eba-0cdd-4147-9b9b-551b6a3b5900", // Sapienza: Key (Oldtown Shop)
    "f3f63371-6af8-4a1b-a894-1525f7fd5adb", // Haven Island: QuestItem Opulent Greentini Ingredient List
    "f4b7fa05-d7f1-4fdf-95cd-e453b49f5a11", // Miami: Keycard Miami AndroidTarget01
    "f4b85a73-245f-49ed-b6f0-6e450c64d05e", // Questitem patient journal a
    "f5f1776c-03bf-4271-aed5-9387fef79234", // Mercer Pickup Medium
    "f61fd964-c3e9-407c-874a-39f905ab34cb", // Ambrose Island: QuestItem Grog SweatyRag
    "f643adc1-f7ba-4688-8eb8-7c192afa1a16", // Mumbai: Prop Key Mumbai ChawlApartmentA
    "f8babc64-d6a5-4e7f-aeb0-3d7a7164e54f", // Key (The Island Courtyard Storage Room)
    "f8fd3a90-c957-49d6-ac69-a312b1bf6828", // Chongqing: Wet Rat Apartment key
    "fa837bf4-3e1a-46e2-bd45-13b7f0568e48", // Santa Fortuna: IntelItem Colombia Blueprint Cocaine Machine
    "fa8837e1-ed10-4201-ad5a-6a336301547b", // Keycard Bangkok Managers Office
    "faaf3a72-69ba-47f7-b71c-5b7ec76f2ab5", // Carpathian Mountains: Key Wolverine (Passenger Cart)
    "fb6c765f-f9d7-4cf6-9f6d-cf32238a0eb4", // Miami: Keycard Miami AndroidTarget03
    "fb7558a6-72c2-4431-9ecf-5b05ddc650d3", // Paris: Invitation HighRoller
    "fc6f5f41-412e-43ed-b98e-fb740285f908", // Miami: Keycard Miami MosesLeeID
    "fd210418-c0f5-4cf8-a384-fe38185eabef", // Dartmoor: Key Ancestral LockerKey
    "fdcc217f-923a-4f95-8d50-61631629a416", // Mendoza: QuestItem Llama Calendar
    "fe1e5126-bde1-451f-9651-cadbeaad730f", // Isle of Sgail: Key (The Island Church)
    "fe674565-0967-4575-9562-fbd0a43efb02", // Hawke's Bay: Keycard Shamrock Basement
    "ff675d29-e5af-4462-b074-144133fa85db", // Ambrose Island: Intelitem Dugong AgentDiary04
};

// Tools and things a level wants 47 to bring somewhere: one lies there for each.
inline constexpr std::string_view c_MapThings[] = {
    "01ed6d15-e26e-4362-b1a6-363684a7d0fd", // Ambrose Island, Bangkok, Berlin: Tool Crowbar
    "14bf3a3c-54c7-4c98-9452-1e7f67da09bf", // Berlin, Carpathian Mountains, Dartmoor: Tool Rusty Nail OneTimeUse
    "22b26943-65dd-4fdc-885a-cbc20a999c9a", // Bangkok: Melee Fish Fugu
    "280739c7-9d93-48b9-840e-694883e76700", // Chongqing, Haven Island, Whittleton Creek: Melee Stethoscope
    "299eae90-4744-4557-b30b-71382cba2839", // Mendoza: Melee Llama WineBottle RedLabel Cabernet
    "2b1bd2af-554e-4ea7-a717-3f6d0eb0215f", // Chongqing, Freelancer, ICA Facility: (S3) Melee GrapePicking Knife
    "3a359494-ee05-4fea-beac-8726233a55bf", // Ambrose Island, Chongqing, Dubai: Melee WhiskyBottle
    "3f9ed406-8de0-4466-b393-38a7f905d859", // Mendoza: Melee Llama WineBottle BlackLabel Malbec
    "40766e9d-eb46-474e-b5ce-927e3e70f0c6", // Mendoza: Melee Llama WineBottle BlueLabel PinotNoir
    "4b0def3b-7378-494d-b885-92c334f2f8cb", // Ambrose Island, Berlin, Chongqing: Melee Colombia Gold Idol
    "58a036dc-79d4-4d64-8bf5-3faafa3cfead", // Ambrose Island: (Melee) Fishinghook
    "5952b621-fee9-4699-809c-8889abadfdb8", // Berlin, Carpathian Mountains, Chongqing: Melee BlueBerryMuffin
    "627a4577-3e26-41b2-8047-155c2da0b992", // Ambrose Island: GROG  Prop Gadget LookingGlass
    "6a6633b6-0bbc-4bc8-9e73-a33b63f2f297", // Table Tennis Ball
    "6adddf7e-6879-4d51-a7e2-6a25ffdca6ae", // Ambrose Island, Bangkok, Berlin: Tool Wrench
    "6b87c27d-0d73-4c63-b852-5a9c7a9ffb90", // Berlin, Dartmoor, Haven Island: (Melee) Feather Duster
    "72cb6124-36eb-4c25-8da0-78d4c5fac459", // Ambrose Island: Melee Durian
    "795c2450-c5d2-4031-a6e3-8c701236441c", // Berlin: QuestItem Fox DrugsBag
    "83d09198-60cd-407a-8c27-2f37460193e9", // Carpathian Mountains: Prop Melee Syringe Serum WOLVERINE
    "8acf667c-071b-4a82-b58c-b1b95c5b71e8", // Bangkok: Poison Pills Baiju ParalyticAntidote
    "8d937ed4-dc85-476b-8048-e96a8900e7bf", // Chongqing, Colorado, ICA Facility: Melee ProstheticArm
    "8f0931b1-3c3a-40e8-941b-70e85c04e580", // Dubai: Greed Cane
    "a1f89118-d345-4367-9423-620c3ef5dfba", // Bangkok, Chongqing, Colorado: Opportunity Lethal Poison (Pills)
    "a804e004-7d45-42c8-87bd-b7cbcffa56cc", // Mumbai: Melee MeasuringTape
    "b2321154-4520-4911-9d94-9256b85e0983", // ICA Facility, Isle of Sgail, Santa Fortuna: Sacrificial Knife
    "b48bc55e-aaf7-4c62-9fbd-07bae9b8e22b", // QUESTITEM Holiday Present
    "bad168bb-3629-42b3-bc57-604b03a81d30", // Chongqing, New York, Whittleton Creek: Melee Package
    "bce6ce09-6ead-4d72-8438-2c7780770e70", // Ambrose Island, Bangkok, Berlin: (Melee) Frying Pan
    "c008f9ce-4029-4ab4-a9c3-52868fe810ff", // Mumbai: Melee ColoredSmoke
    "c664eb1a-41d8-4d0a-a393-d5f66f055e5e", // Hawke's Bay: Squeaky Toy Kiwi
    "c82fefa7-febe-46c8-90ec-c945fbef0cb4", // Miami: Octane Booster
    "cb34f363-3534-46ff-b036-d49f1329f300", // Hawke's Bay, Isle of Sgail, Mendoza: Melee Torch
    "cbc38627-a3c4-4116-8731-ace217a831e7", // Mumbai: Melee SwitchStandLever
    "cdfe7f81-a275-4279-b126-71f93dda32bf", // Santa Fortuna: Melee Bloody Cocaine Brick
    "d2f4e54f-1eb8-482d-9732-a9159b1a9229", // Santa Fortuna: Colombia Melee Cocaine Bus
    "d5f7e973-fbd8-477e-a34e-37985bedd831", // Dubai: (Container) Gold Briefcase
    "e45c295d-60dd-4cba-a01b-0dc1b6f1b17c", // Hokkaido, Isle of Sgail, Miami: Experimental medicine
    "ffcb781c-42a1-4d6d-9e1f-30603b7b3e5f", // Ambrose Island, Berlin, Chongqing: Melee Driftwood
};

// (Lower-case ids.)
inline bool IsMapFind(std::string_view p_Id) { return std::binary_search(std::begin(c_MapFinds), std::end(c_MapFinds), p_Id); }
inline bool IsMapThing(std::string_view p_Id) { return std::binary_search(std::begin(c_MapThings), std::end(c_MapThings), p_Id); }

} // namespace coop
