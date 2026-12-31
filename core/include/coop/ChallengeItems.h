#pragma once

// Items the challenges of every map wait for each player to pick up (0.15.0 sync fix 24), by repository id.
// The missions' own objectives are in ObjectiveItems.h; these were gone through map by map in the challenge
// definitions (Peacock's contract data, ItemPickedUp). Weapons and things that lie about in numbers (rat
// poison, bananas, coconuts) are left out: they stay as any other item.

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>

namespace coop {

// Papers, keys, codes, remotes: picked up by one, the other gets one too.
inline constexpr std::string_view c_ChallengeFinds[] = {
    "0534286f-22a0-45de-8964-ddd44d6f0c5f", // Marrakesh: invitation
    "091b69e6-be1f-461d-918c-a9ab554cfcca", // Dubai: keycard
    "1d71317b-5cee-45a8-b560-2fddbe68a5f8", // Newyork: janitor's key
    "2092f606-e9e5-4525-be09-9b4d6b597f2c", // Marrakesh: headmaster's key
    "21651516-90a3-4a02-bc8b-600beb153684", // Marrakesh: membership card
    "2d0293ca-4d7c-471d-9189-2c6a9506a710", // Newyork: high security keycard
    "303ecf9a-50ad-4a90-a705-324ef225c0ac", // Miami: blackmail
    "3882a95e-99a0-409e-87b1-74d320463347", // Miami: expo keycard
    "38efe99b-db11-436e-9698-2fa5dc065f06", // Haven: intel
    "3e176a59-7be7-4b10-a62b-41b4206d0b19", // Dubai: penthouse key
    "45213c3c-2d0f-49f2-8cea-311597cce70a", // Miami: event key
    "47cb1ec6-670b-4b21-8123-b0effbf4009e", // Hokkaido: remote
    "50333564-9467-4310-8b96-295a5965bbe7", // Paris: invitation
    "52c08c7e-6a63-414d-b747-39b4fbe8fa06", // Colorado: badge
    "542ea1a3-dd43-4a3a-839b-66f65bd4a880", // Haven: intel
    "55d34557-5b46-422f-84ce-7bb13cfcef96", // Paris: dongle
    "5f9481cf-3cbf-4f9c-9394-c60d23753681", // Miami: VIP invitation
    "6402fd8f-adcf-42c5-adba-49b9bed22c64", // Dartmoor: case file
    "70b23b30-1a99-4f93-afdf-fee6b8c48a77", // Bangkok: safe combination
    "7ad545d9-b63f-4246-a529-d7432b6be939", // Haven: intel
    "7b5f8f1c-06a3-4ea7-bb27-8d39d5916e86", // Santafortuna: jungle key
    "918de690-aff2-41cc-acdd-e1ebb3953a9d", // Chongqing: flyer
    "9c14b7fc-667e-4967-af96-22d69db518a1", // Santafortuna: love letter
    "9ce93fdf-95fb-48a2-920a-f737cc8b4c61", // Sapienza: video
    "a10ff3bb-d4eb-44b4-8a95-62b7f08430a9", // Newyork: files
    "afdd059f-648d-4734-bcd5-9b9ca194ac4e", // Haven: intel
    "b4040a95-bc37-4602-a883-7e22de4f6410", // Haven: intel
    "bddd1165-2da4-43ba-a61c-0ce9ec3c6d3f", // Marrakesh: safe combination
    "c9f0b076-0ade-4795-b3ae-901b58292e69", // Facility: slides
    "ca823f24-efab-4818-9456-a1fc319c9662", // Haven: intel
    "e3640fa0-96cf-4b96-8a6d-6cfdd06b2781", // Sapienza: lab keycard
    "e83c4ea3-e964-43b0-9804-55cfbb32c83a", // Paris: fireworks remote
    "e99d4c2d-e668-46c3-a8e0-bd7be8d30681", // Haven: intel
    "ee25fc91-e42e-4044-99b4-b3c4206d250d", // Colorado: battery
};

// Bulky, or something to be caught with: nobody finds one in their pocket. One lies there for each.
inline constexpr std::string_view c_ChallengeThings[] = {
    "31f36818-623f-4c92-892f-d7b19bb325e1", // Paris: a thing its challenge collects
    "3a8207bb-84f5-438f-8f30-5c83aef2af80", // Whittleton: hatchet
    "3fbd6da4-c61c-40d6-9494-8277d2e172e4", // Mendoza: grapevine
    "4eede7ee-582b-49a4-b438-2418d82671d9", // Dartmoor: cane
    "58769c58-3e70-4746-be8e-4c7114f8c2bb", // Dartmoor: unicorn
    "58dceb1c-d7db-41dc-9750-55e3ab87fdf0", // Paris: a thing its challenge collects
    "706cb615-e66d-49f3-86bb-899fa7117bcf", // Dubai: skyscraper model
    "94f52181-b9ec-4363-baef-d53b4e424b74", // Paris: a thing its challenge collects
    "af8a7b6c-692c-4a76-b9bc-2b91ce32bcbc", // Colorado: explosive
    "b4d4ed1a-0687-48a9-a731-0e3b99494eb6", // Dubai: scimitar
    "b86b9ece-c929-44f6-8903-8f2c817e2a19", // Paris: a thing its challenge collects
    "c6e9414e-e2ce-470a-95bd-14cd25225878", // Miami: cocaine
    "c86ce2f4-7bd1-4949-acc4-54e5428d9396", // Paris: a thing its challenge collects
    "cad726d7-331d-4601-9723-6b8a17e5f91b", // Miami: fish
    "ce8e7099-e60d-47e8-bfd6-4918777f2c8b", // Paris: a thing its challenge collects
    "e55eb9a4-e79c-43c7-970b-79e94e7683b7", // Paris: a thing its challenge collects
    "e755471f-e6fd-438f-b343-7c98fbb50107", // Paris: a thing its challenge collects
};

// (Lower-case ids.)
inline bool IsChallengeFind(std::string_view p_Id) { return std::binary_search(std::begin(c_ChallengeFinds), std::end(c_ChallengeFinds), p_Id); }
inline bool IsChallengeThing(std::string_view p_Id) { return std::binary_search(std::begin(c_ChallengeThings), std::end(c_ChallengeThings), p_Id); }

} // namespace coop
