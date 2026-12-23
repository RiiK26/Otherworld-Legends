/*
 * FreeStore.cpp — Otherworld Legends
 *
 * Sets in-game currency prices in lobby shops to 0 while enabled, with full
 * backup & restore on toggle-off and DLL unload:
 *   - Lobby Store (ProductData / PurchasesStore) non-IAP items ONLY
 *     (SoulStone, BlueStone/Sapphire, RedStone/Ruby; RealMoney/IAP untouched)
 *   - Hero Main Skills & Skill Styles (ProductData — BlueStone)
 *   - Hero & Skin Fragment Unlock Costs (DataManager.ProductPriceConfigData)
 *   - Lobby NPC Skin Unlocks (DataManager.NPCSkinConfigData — Skin Fragments)
 *   - Mary's Bar Drinks & Missing-Ingredient Buyouts
 *     (DataManager.BartendFormulaData / BartendMaterialData — Soul Stones)
 *   - Garden Seeds & Flowerbed Unlock (PlantSeedUI / PlantSeedUIQuick / FlowerbedUnlockUI)
 *   - Season Coin & Limited-Time Event Exchange Shops
 *     (DailyChallengeSeasonCoinExchangeConfig / LimitTimeActivityUI / SkinFragmentLimitTimeActivityUI)
 *     (Excludes Moye shop products to avoid MoyeExchangeCatalog.Validate rejection.)
 *   - Hero Upgrades:
 *     - Normal / Asura Hero Level-Up (LevelAbilityEx.UpgradeResources)
 *     - Naga Hero Chakra / Naga Power Upgrades (NagaPowerEx.UpgradeResources)
 *     - Mythic Hero Divinity Tree Nodes (MythicDivinityConfig.BrunhildFallbackTree & TreeCache)
 *   - Power of Asura Reset & Extra Scheme Unlock Costs (AsuraPowerUI.resetRedStonePrice / CommonCostUI)
 *
 * Runs on Unity's main thread inside a UnityEngine.Time::get_unscaledTime hook.
 */

#include "FreeStore.hpp"
#include "../../Modules/Hooks/Hooks.hpp"                     // IWYU pragma: keep
#include "../../Modules/Hooks/Offsets.hpp"
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep
#include "../../Modules/Menu/Menu.hpp"

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Features::Economy::FreeStore
{
  namespace
  {
    // ProductPriceType enum values (GameLogic.dll)
    constexpr int32_t kPriceTypeRealMoney     = 0;  // Strictly excluded — never touched
    constexpr int32_t kPriceTypeSoulStone     = 1;
    constexpr int32_t kPriceTypeBlueStone     = 2;
    constexpr int32_t kPriceTypeRedStone      = 3;

    constexpr float kDynamicRescanIntervalSec = 0.25f;

    enum class DynamicRootKind : uint8_t
    {
      SeasonCoinCachedPackage,
      LimitTimeActivitySingleton,
      SkinFragmentActivitySingleton,
      FlowerbedUnlockSingleton,
      CommonCostSingleton,
    };

    struct FloatBackup
    {
      uintptr_t address  = 0;
      float     original = 0.0f;
    };

    struct IntBackup
    {
      uintptr_t address  = 0;
      int32_t   original = 0;
    };

    struct DynamicIntBackup
    {
      DynamicRootKind rootKind = DynamicRootKind::SeasonCoinCachedPackage;
      void*           rootObj  = nullptr;
      uintptr_t       address  = 0;
      int32_t         original = 0;
    };

    struct DictLayoutCache
    {
      int stride      = -1;
      int entryBase   = -1;
      int valueOffset = -1;
    };

    // Cached IL2CPP classes, methods, and one-time resolved field offsets
    Unity::il2cppClass* s_ProductDataClass            = nullptr;
    Unity::il2cppClass* s_ProductPriceClass           = nullptr;
    Unity::il2cppClass* s_IapJewGoodsClass            = nullptr;
    Unity::il2cppClass* s_DataManagerClass            = nullptr;
    Unity::il2cppClass* s_ProductPriceConfigClass     = nullptr;
    Unity::il2cppClass* s_NpcSkinConfigClass          = nullptr;
    Unity::il2cppClass* s_BartendFormulaClass         = nullptr;
    Unity::il2cppClass* s_BartendMaterialClass        = nullptr;
    Unity::il2cppClass* s_PlantSeedUIClass            = nullptr;
    Unity::il2cppClass* s_PlantSeedUIQuickClass       = nullptr;
    Unity::il2cppClass* s_FlowerbedUnlockUIClass      = nullptr;
    Unity::il2cppClass* s_SeasonExchangeCfgClass      = nullptr;
    Unity::il2cppClass* s_LimitActivityPkgClass       = nullptr;
    Unity::il2cppClass* s_LimitActivityUnitClass      = nullptr;
    Unity::il2cppClass* s_LimitTimeActivityUIClass    = nullptr;
    Unity::il2cppClass* s_SkinFragActivityUIClass     = nullptr;
    Unity::il2cppClass* s_SkinFragPkgClass            = nullptr;
    Unity::il2cppClass* s_SkinFragUnitClass           = nullptr;
    Unity::il2cppClass* s_LevelAbilityExClass         = nullptr;
    Unity::il2cppClass* s_NagaPowerExClass            = nullptr;
    Unity::il2cppClass* s_MythicDivinityConfigClass   = nullptr;
    Unity::il2cppClass* s_MythicDivinityTreeClass     = nullptr;
    Unity::il2cppClass* s_MythicDivinityNodeClass     = nullptr;
    Unity::il2cppClass* s_MythicDivinityCostClass     = nullptr;
    Unity::il2cppClass* s_AsuraPowerUIClass           = nullptr;
    Unity::il2cppClass* s_CommonCostUIClass           = nullptr;
    Unity::il2cppClass* s_UnityObjectClass            = nullptr;

    Unity::il2cppMethodInfo* s_GetJewPackageMethod    = nullptr;
    Unity::il2cppMethodInfo* s_GetHeroMainSkillMethod = nullptr;
    Unity::il2cppMethodInfo* s_GetHeroStyleMethod     = nullptr;
    Unity::il2cppMethodInfo* s_HeroLevelUpCostMethod  = nullptr;
    Unity::il2cppMethodInfo* s_NagaUpgradeCostMethod  = nullptr;

    // One-time cached field offsets
    int s_OffProductPriceType                         = -1;
    int s_OffProductPriceAmount                       = -1;
    int s_OffProductPriceIapId                        = -1;
    int s_OffJewGoodsPrices                           = -1;
    int s_OffLimitPkgData                             = -1;
    int s_OffLimitPkgExchangeData                     = -1;
    int s_OffLimitUnitCost                            = -1;
    int s_OffLimitUIChristmas                         = -1;
    int s_OffLimitUISpring                            = -1;
    int s_OffLimitUIAnniversary                       = -1;
    int s_OffLimitUIHalloween                         = -1;
    int s_OffLimitUISeasonCoin                        = -1;
    int s_OffLimitUICurrentData                       = -1;
    int s_OffSkinFragUIProducts                       = -1;
    int s_OffSkinFragPkgData                          = -1;
    int s_OffSkinFragPkgCostDic                       = -1;
    int s_OffSkinFragUnitCost                         = -1;
    int s_OffFlowerbedUnlockPrice                     = -1;
    int s_OffMythicTreeNodes                          = -1;
    int s_OffMythicNodeCost                           = -1;
    int s_OffMythicCostSoul                           = -1;
    int s_OffMythicCostBlue                           = -1;
    int s_OffMythicCostRed                            = -1;
    int s_OffCommonCostCurrentCost                    = -1;
    int s_OffUnityCachedPtr                           = -1;

    std::unordered_map<Unity::il2cppClass*, std::pair<int, int>> s_EnumDictFieldCache;
    std::unordered_map<Unity::il2cppClass*, DictLayoutCache>     s_DictLayoutCache;

    // Permanent-table completion flags (avoid redundant rescans)
    bool s_DoneProductHero        = false;
    bool s_DoneProductSkin        = false;
    bool s_DoneProductStyleDef    = false;
    bool s_DoneProductJew         = false;
    bool s_DoneProductMainSkill   = false;
    bool s_DoneProductHeroStyle   = false;
    bool s_DonePriceConfigDic     = false;
    bool s_DoneNpcSkinDic         = false;
    bool s_DoneBartendFormulaDic  = false;
    bool s_DoneBartendMatDic      = false;
    bool s_DonePlantSeedDic       = false;
    bool s_DonePlantSeedQuickDic  = false;
    bool s_DoneSeasonDefaultArr   = false;
    bool s_DoneHeroLevelUpArr     = false;
    bool s_DoneNagaUpgradeArr     = false;
    bool s_DoneMythicFallbackTree = false;
    bool s_DoneAsuraResetPrice    = false;

    // Last-patched dynamic roots (avoid redundant rescans when unchanged)
    void* s_LastSeasonCachedPkg   = nullptr;
    void* s_LastLimitTimeUI       = nullptr;
    void* s_LastLimitCurrentPkg   = nullptr;
    void* s_LastSkinFragUI        = nullptr;
    void* s_LastSkinFragCostDic   = nullptr;
    void* s_LastMythicTreeEntries = nullptr;
    int   s_LastMythicTreeCount   = -1;

    // Backup stores & address deduplication
    std::vector<FloatBackup>      s_PermFloatBackups;
    std::vector<IntBackup>        s_PermIntBackups;
    std::vector<DynamicIntBackup> s_DynIntBackups;
    std::unordered_set<uintptr_t> s_PatchedAddrs;
    bool                          s_HasAsuraResetPriceBackup = false;
    int32_t                       s_OrigAsuraResetPrice      = 0;

    std::mutex s_StateMutex;
    bool       s_Applied               = false;
    bool       s_InHook                = false;
    float      s_LastScanTime          = -10.0f;

    using GetUnscaledTime_t            = float(__fastcall*)(const void* method);
    GetUnscaledTime_t oGetUnscaledTime = nullptr;
    void*             s_HookTarget     = nullptr;

    bool IsValidPtr(const void* p) { return p && reinterpret_cast<uintptr_t>(p) >= 0x10000; }

    bool IsUnityObjectAlive(const void* obj)
    {
      if (!IsValidPtr(obj))
        return false;
      if (s_OffUnityCachedPtr < 0)
        return true;
      void* nativePtr = *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(obj) + s_OffUnityCachedPtr);
      return IsValidPtr(nativePtr);
    }

    void ResetScanFlags()
    {
      s_DoneProductHero        = false;
      s_DoneProductSkin        = false;
      s_DoneProductStyleDef    = false;
      s_DoneProductJew         = false;
      s_DoneProductMainSkill   = false;
      s_DoneProductHeroStyle   = false;
      s_DonePriceConfigDic     = false;
      s_DoneNpcSkinDic         = false;
      s_DoneBartendFormulaDic  = false;
      s_DoneBartendMatDic      = false;
      s_DonePlantSeedDic       = false;
      s_DonePlantSeedQuickDic  = false;
      s_DoneSeasonDefaultArr   = false;
      s_DoneHeroLevelUpArr     = false;
      s_DoneNagaUpgradeArr     = false;
      s_DoneMythicFallbackTree = false;
      s_DoneAsuraResetPrice    = false;

      s_LastSeasonCachedPkg    = nullptr;
      s_LastLimitTimeUI        = nullptr;
      s_LastLimitCurrentPkg    = nullptr;
      s_LastSkinFragUI         = nullptr;
      s_LastSkinFragCostDic    = nullptr;
      s_LastMythicTreeEntries  = nullptr;
      s_LastMythicTreeCount    = -1;
    }

    void EnsureResolved()
    {
      if (!s_ProductDataClass)
        s_ProductDataClass = IL2CPP::Class::Find("ProductData");
      if (!s_ProductPriceClass)
        s_ProductPriceClass = IL2CPP::Class::Find("ProductData/ProductPrice");
      if (!s_IapJewGoodsClass)
        s_IapJewGoodsClass = IL2CPP::Class::Find("ProductData/IapJewGoodsData");
      if (!s_DataManagerClass)
        s_DataManagerClass = IL2CPP::Class::Find("DataManager");
      if (!s_ProductPriceConfigClass)
        s_ProductPriceConfigClass = IL2CPP::Class::Find("ProductPriceConfig");
      if (!s_NpcSkinConfigClass)
        s_NpcSkinConfigClass = IL2CPP::Class::Find("NPCSkinConfig");
      if (!s_BartendFormulaClass)
        s_BartendFormulaClass = IL2CPP::Class::Find("BartendFormula");
      if (!s_BartendMaterialClass)
        s_BartendMaterialClass = IL2CPP::Class::Find("BartendMaterial");
      if (!s_PlantSeedUIClass)
        s_PlantSeedUIClass = IL2CPP::Class::Find("PlantSeedUI");
      if (!s_PlantSeedUIQuickClass)
        s_PlantSeedUIQuickClass = IL2CPP::Class::Find("PlantSeedUIQuick");
      if (!s_FlowerbedUnlockUIClass)
        s_FlowerbedUnlockUIClass = IL2CPP::Class::Find("FlowerbedUnlockUI");
      if (!s_SeasonExchangeCfgClass)
        s_SeasonExchangeCfgClass = IL2CPP::Class::Find("DailyChallengeSeasonCoinExchangeConfig");
      if (!s_LimitActivityPkgClass)
        s_LimitActivityPkgClass = IL2CPP::Class::Find("LimitActivityPackage");
      if (!s_LimitActivityUnitClass)
        s_LimitActivityUnitClass = IL2CPP::Class::Find("LimitActivityUnit");
      if (!s_LimitTimeActivityUIClass)
        s_LimitTimeActivityUIClass = IL2CPP::Class::Find("LimitTimeActivityUI");
      if (!s_SkinFragActivityUIClass)
        s_SkinFragActivityUIClass = IL2CPP::Class::Find("SkinFragmentLimitTimeActivityUI");
      if (!s_SkinFragPkgClass)
        s_SkinFragPkgClass = IL2CPP::Class::Find("SkinFragmentLimitActivityPackage");
      if (!s_SkinFragUnitClass)
        s_SkinFragUnitClass = IL2CPP::Class::Find("SkinFragmentLimitActivityUnit");
      if (!s_LevelAbilityExClass)
        s_LevelAbilityExClass = IL2CPP::Class::Find("LevelAbilityEx");
      if (!s_NagaPowerExClass)
        s_NagaPowerExClass = IL2CPP::Class::Find("NagaPowerEx");
      if (!s_MythicDivinityConfigClass)
        s_MythicDivinityConfigClass = IL2CPP::Class::Find("MythicDivinityConfig");
      if (!s_MythicDivinityTreeClass)
        s_MythicDivinityTreeClass = IL2CPP::Class::Find("MythicDivinityTreeConfig");
      if (!s_MythicDivinityNodeClass)
        s_MythicDivinityNodeClass = IL2CPP::Class::Find("MythicDivinityNodeConfig");
      if (!s_MythicDivinityCostClass)
        s_MythicDivinityCostClass = IL2CPP::Class::Find("MythicDivinityNodeCost");
      if (!s_AsuraPowerUIClass)
        s_AsuraPowerUIClass = IL2CPP::Class::Find("AsuraPowerUI");
      if (!s_CommonCostUIClass)
        s_CommonCostUIClass = IL2CPP::Class::Find("CommonCostUI");
      if (!s_UnityObjectClass)
        s_UnityObjectClass = IL2CPP::Class::Find("UnityEngine.Object");

      if (s_ProductDataClass) {
        if (!s_GetJewPackageMethod)
          s_GetJewPackageMethod =
            IL2CPP::Class::Utils::GetMethodInfo(s_ProductDataClass, "get_GoodsData_JewPackage", 0);
        if (!s_GetHeroMainSkillMethod)
          s_GetHeroMainSkillMethod =
            IL2CPP::Class::Utils::GetMethodInfo(s_ProductDataClass, "get_GoodsData_HeroMainSkill", 0);
        if (!s_GetHeroStyleMethod)
          s_GetHeroStyleMethod = IL2CPP::Class::Utils::GetMethodInfo(s_ProductDataClass, "get_GoodsData_HeroStyle", 0);
      }

      if (s_LevelAbilityExClass && !s_HeroLevelUpCostMethod)
        s_HeroLevelUpCostMethod = IL2CPP::Class::Utils::GetMethodInfo(s_LevelAbilityExClass, "GetUpgradeResources", 1);
      if (s_NagaPowerExClass && !s_NagaUpgradeCostMethod)
        s_NagaUpgradeCostMethod = IL2CPP::Class::Utils::GetMethodInfo(s_NagaPowerExClass, "GetUpgradeResources", 1);

      if (s_ProductPriceClass && s_OffProductPriceType < 0) {
        s_OffProductPriceType   = IL2CPP::Class::Utils::GetFieldOffset(s_ProductPriceClass, "type");
        s_OffProductPriceAmount = IL2CPP::Class::Utils::GetFieldOffset(s_ProductPriceClass, "gameResourcesPrice");
        s_OffProductPriceIapId  = IL2CPP::Class::Utils::GetFieldOffset(s_ProductPriceClass, "iapProductID");
      }

      if (s_IapJewGoodsClass && s_OffJewGoodsPrices < 0)
        s_OffJewGoodsPrices = IL2CPP::Class::Utils::GetFieldOffset(s_IapJewGoodsClass, "prices");

      if (s_LimitActivityPkgClass && s_OffLimitPkgData < 0) {
        s_OffLimitPkgData         = IL2CPP::Class::Utils::GetFieldOffset(s_LimitActivityPkgClass, "data");
        s_OffLimitPkgExchangeData = IL2CPP::Class::Utils::GetFieldOffset(s_LimitActivityPkgClass, "exchangeData");
      }

      if (s_LimitActivityUnitClass && s_OffLimitUnitCost < 0)
        s_OffLimitUnitCost = IL2CPP::Class::Utils::GetFieldOffset(s_LimitActivityUnitClass, "exchangePerCost");

      if (s_LimitTimeActivityUIClass && s_OffLimitUICurrentData < 0) {
        s_OffLimitUIChristmas   = IL2CPP::Class::Utils::GetFieldOffset(s_LimitTimeActivityUIClass, "christmasData");
        s_OffLimitUISpring      = IL2CPP::Class::Utils::GetFieldOffset(s_LimitTimeActivityUIClass, "springData");
        s_OffLimitUIAnniversary = IL2CPP::Class::Utils::GetFieldOffset(s_LimitTimeActivityUIClass, "anniversaryData");
        s_OffLimitUIHalloween   = IL2CPP::Class::Utils::GetFieldOffset(s_LimitTimeActivityUIClass, "halloweenData");
        s_OffLimitUISeasonCoin  = IL2CPP::Class::Utils::GetFieldOffset(s_LimitTimeActivityUIClass, "seasonCoinData");
        s_OffLimitUICurrentData = IL2CPP::Class::Utils::GetFieldOffset(s_LimitTimeActivityUIClass, "_currentData");
      }

      if (s_SkinFragActivityUIClass && s_OffSkinFragUIProducts < 0)
        s_OffSkinFragUIProducts = IL2CPP::Class::Utils::GetFieldOffset(s_SkinFragActivityUIClass, "productsData");

      if (s_SkinFragPkgClass && s_OffSkinFragPkgData < 0) {
        s_OffSkinFragPkgData = IL2CPP::Class::Utils::GetFieldOffset(s_SkinFragPkgClass, "data");
        s_OffSkinFragPkgCostDic =
          IL2CPP::Class::Utils::GetFieldOffset(s_SkinFragPkgClass, "_archiveToOnceNeedFragmentCount");
      }

      if (s_SkinFragUnitClass && s_OffSkinFragUnitCost < 0)
        s_OffSkinFragUnitCost = IL2CPP::Class::Utils::GetFieldOffset(s_SkinFragUnitClass, "onceNeedFragmentCount");

      if (s_FlowerbedUnlockUIClass && s_OffFlowerbedUnlockPrice < 0)
        s_OffFlowerbedUnlockPrice = IL2CPP::Class::Utils::GetFieldOffset(s_FlowerbedUnlockUIClass, "price");

      if (s_MythicDivinityTreeClass && s_OffMythicTreeNodes < 0)
        s_OffMythicTreeNodes = IL2CPP::Class::Utils::GetFieldOffset(s_MythicDivinityTreeClass, "Nodes");

      if (s_MythicDivinityNodeClass && s_OffMythicNodeCost < 0)
        s_OffMythicNodeCost = IL2CPP::Class::Utils::GetFieldOffset(s_MythicDivinityNodeClass, "Cost");

      if (s_MythicDivinityCostClass && s_OffMythicCostSoul < 0) {
        const int rawSoul = IL2CPP::Class::Utils::GetFieldOffset(s_MythicDivinityCostClass, "SoulStone");
        const int rawBlue = IL2CPP::Class::Utils::GetFieldOffset(s_MythicDivinityCostClass, "BlueStone");
        const int rawRed  = IL2CPP::Class::Utils::GetFieldOffset(s_MythicDivinityCostClass, "RedStone");
        if (rawSoul >= 0 && rawBlue >= 0 && rawRed >= 0) {
          const int baseOff   = std::min({rawSoul, rawBlue, rawRed});
          s_OffMythicCostSoul = rawSoul - baseOff;
          s_OffMythicCostBlue = rawBlue - baseOff;
          s_OffMythicCostRed  = rawRed - baseOff;
        }
      }

      if (s_CommonCostUIClass && s_OffCommonCostCurrentCost < 0)
        s_OffCommonCostCurrentCost = IL2CPP::Class::Utils::GetFieldOffset(s_CommonCostUIClass, "currentCost");

      if (s_UnityObjectClass && s_OffUnityCachedPtr < 0)
        s_OffUnityCachedPtr = IL2CPP::Class::Utils::GetFieldOffset(s_UnityObjectClass, "m_CachedPtr");
    }

    void* GetLiveDynamicRoot(DynamicRootKind kind)
    {
      switch (kind) {
      case DynamicRootKind::SeasonCoinCachedPackage :
        return s_SeasonExchangeCfgClass
               ? IL2CPP::Class::Utils::GetStaticField(s_SeasonExchangeCfgClass, "_cachedPackage")
               : nullptr;
      case DynamicRootKind::LimitTimeActivitySingleton :
        return s_LimitTimeActivityUIClass
               ? IL2CPP::Class::Utils::GetStaticField(s_LimitTimeActivityUIClass, "__singleton")
               : nullptr;
      case DynamicRootKind::SkinFragmentActivitySingleton :
        return s_SkinFragActivityUIClass ? IL2CPP::Class::Utils::GetStaticField(s_SkinFragActivityUIClass, "_singleton")
                                         : nullptr;
      case DynamicRootKind::FlowerbedUnlockSingleton :
        return s_FlowerbedUnlockUIClass ? IL2CPP::Class::Utils::GetStaticField(s_FlowerbedUnlockUIClass, "_singleton")
                                        : nullptr;
      case DynamicRootKind::CommonCostSingleton :
        return s_CommonCostUIClass ? IL2CPP::Class::Utils::GetStaticField(s_CommonCostUIClass, "_singleton") : nullptr;
      }
      return nullptr;
    }

    void ZeroPermFloat(uintptr_t addr)
    {
      if (addr < 0x10000)
        return;
      auto* ptr = reinterpret_cast<float*>(addr);
      if (*ptr == 0.0f)
        return;

      if (s_PatchedAddrs.insert(addr).second)
        s_PermFloatBackups.push_back({addr, *ptr});
      *ptr = 0.0f;
    }

    void ZeroPermInt(uintptr_t addr)
    {
      if (addr < 0x10000)
        return;
      auto* ptr = reinterpret_cast<int32_t*>(addr);
      if (*ptr == 0)
        return;

      if (s_PatchedAddrs.insert(addr).second)
        s_PermIntBackups.push_back({addr, *ptr});
      *ptr = 0;
    }

    void ZeroDynamicInt(DynamicRootKind kind, void* rootObj, uintptr_t addr)
    {
      if (!IsValidPtr(rootObj) || addr < 0x10000)
        return;
      auto* ptr = reinterpret_cast<int32_t*>(addr);
      if (*ptr == 0)
        return;

      if (s_PatchedAddrs.insert(addr).second)
        s_DynIntBackups.push_back({kind, rootObj, addr, *ptr});
      *ptr = 0;
    }

    void PatchProductPriceObj(void* priceObj)
    {
      if (
        !IsValidPtr(priceObj) || s_OffProductPriceType < 0 || s_OffProductPriceAmount < 0 || s_OffProductPriceIapId < 0
      )
        return;

      const auto    base      = reinterpret_cast<uintptr_t>(priceObj);
      const int32_t priceType = *reinterpret_cast<const int32_t*>(base + s_OffProductPriceType);
      const uint8_t hasIapId  = *reinterpret_cast<const uint8_t*>(base + s_OffProductPriceIapId);

      // Strictly only touch in-game currency prices; never touch RealMoney / IAP items.
      if (priceType == kPriceTypeRealMoney)
        return;
      if (priceType != kPriceTypeSoulStone && priceType != kPriceTypeBlueStone && priceType != kPriceTypeRedStone)
        return;
      if (hasIapId != 0)
        return;

      ZeroPermFloat(base + s_OffProductPriceAmount);
    }

    void PatchProductPriceList(void* listObj)
    {
      if (!IsValidPtr(listObj))
        return;

      const auto listBase = reinterpret_cast<uintptr_t>(listObj);
      const int  size     = *reinterpret_cast<const int*>(listBase + Offsets::CLR::List_size);
      if (size <= 0 || size > 10000)
        return;

      void* items = *reinterpret_cast<void**>(listBase + Offsets::CLR::List_items);
      if (!IsValidPtr(items))
        return;

      const auto itemsBase = reinterpret_cast<uintptr_t>(items);
      const int  arrLen    = *reinterpret_cast<const int*>(itemsBase + Offsets::CLR::Array_length);
      const int  count     = std::min(size, arrLen);
      auto**     elements  = reinterpret_cast<void**>(itemsBase + Offsets::CLR::Array_data);

      for (int i = 0; i < count; ++i)
        PatchProductPriceObj(elements[i]);
    }

    bool PatchEnumDictOfPriceLists(void* enumDictObj)
    {
      if (!IsValidPtr(enumDictObj))
        return false;

      Unity::il2cppClass* cls = IL2CPP::Class::Utils::GetObjectClass(enumDictObj);
      if (!cls)
        return false;

      auto it = s_EnumDictFieldCache.find(cls);
      if (it == s_EnumDictFieldCache.end()) {
        const int valuesOff = IL2CPP::Class::Utils::GetFieldOffset(cls, "_values");
        const int flagsOff  = IL2CPP::Class::Utils::GetFieldOffset(cls, "_flags");
        it                  = s_EnumDictFieldCache.emplace(cls, std::make_pair(valuesOff, flagsOff)).first;
      }

      const int valuesOff = it->second.first;
      const int flagsOff  = it->second.second;
      if (valuesOff < 0)
        return false;

      const auto dictBase  = reinterpret_cast<uintptr_t>(enumDictObj);
      void*      valuesArr = *reinterpret_cast<void**>(dictBase + valuesOff);
      if (!IsValidPtr(valuesArr))
        return false;

      void*      flagsArr   = (flagsOff >= 0) ? *reinterpret_cast<void**>(dictBase + flagsOff) : nullptr;
      const auto valuesBase = reinterpret_cast<uintptr_t>(valuesArr);
      const int  len        = *reinterpret_cast<const int*>(valuesBase + Offsets::CLR::Array_length);
      if (len <= 0 || len > 50000)
        return false;

      int            flagsLen = 0;
      const uint8_t* flags    = nullptr;
      if (IsValidPtr(flagsArr)) {
        const auto flagsBase = reinterpret_cast<uintptr_t>(flagsArr);
        flagsLen             = *reinterpret_cast<const int*>(flagsBase + Offsets::CLR::Array_length);
        flags                = reinterpret_cast<const uint8_t*>(flagsBase + Offsets::CLR::Array_data);
      }

      auto** lists = reinterpret_cast<void**>(valuesBase + Offsets::CLR::Array_data);
      for (int i = 0; i < len; ++i) {
        if (flags && i < flagsLen && flags[i] == 0)
          continue;
        PatchProductPriceList(lists[i]);
      }
      return true;
    }

    bool PatchJewPackageList(void* jewListObj)
    {
      if (!IsValidPtr(jewListObj) || s_OffJewGoodsPrices < 0)
        return false;

      const auto listBase = reinterpret_cast<uintptr_t>(jewListObj);
      const int  size     = *reinterpret_cast<const int*>(listBase + Offsets::CLR::List_size);
      if (size <= 0 || size > 1000)
        return false;

      void* items = *reinterpret_cast<void**>(listBase + Offsets::CLR::List_items);
      if (!IsValidPtr(items))
        return false;

      const auto itemsBase = reinterpret_cast<uintptr_t>(items);
      const int  arrLen    = *reinterpret_cast<const int*>(itemsBase + Offsets::CLR::Array_length);
      const int  count     = std::min(size, arrLen);
      auto**     elements  = reinterpret_cast<void**>(itemsBase + Offsets::CLR::Array_data);

      for (int i = 0; i < count; ++i) {
        void* jewGoods = elements[i];
        if (!IsValidPtr(jewGoods))
          continue;
        void* pricesList = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(jewGoods) + s_OffJewGoodsPrices);
        PatchProductPriceList(pricesList);
      }
      return true;
    }

    bool ResolveDictLayout(void* entriesArr, DictLayoutCache& outLayout)
    {
      Unity::il2cppClass* arrClass = IL2CPP::Class::Utils::GetObjectClass(entriesArr);
      if (!arrClass)
        return false;

      auto it = s_DictLayoutCache.find(arrClass);
      if (it != s_DictLayoutCache.end()) {
        outLayout = it->second;
        return outLayout.stride > 0 && outLayout.valueOffset >= 0;
      }

      DictLayoutCache layout{};
      layout.stride                  = IL2CPP::Class::Utils::GetArrayElementSize(arrClass);
      Unity::il2cppClass* entryClass = IL2CPP::Class::Utils::GetElementClass(arrClass);

      if (layout.stride > 0 && entryClass) {
        int rawHash = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "hashCode");
        if (rawHash < 0)
          rawHash = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "_hashCode");

        int rawVal = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "value");
        if (rawVal < 0)
          rawVal = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "_value");

        if (rawHash >= 0 && rawVal >= rawHash) {
          layout.entryBase   = rawHash;
          layout.valueOffset = rawVal - rawHash;
        }
      }

      s_DictLayoutCache.emplace(arrClass, layout);
      outLayout = layout;
      return outLayout.stride > 0 && outLayout.valueOffset >= 0;
    }

    bool PatchDictIntValue(
      void*               dictObj,
      bool                isDynamic,
      DynamicRootKind     dynKind,
      void*               dynRoot,
      Unity::il2cppClass* valueStructClass,
      const char*         structFieldName
    )
    {
      if (!IsValidPtr(dictObj))
        return false;

      const auto dictBase = reinterpret_cast<uintptr_t>(dictObj);
      void*      entries  = *reinterpret_cast<void**>(dictBase + Offsets::CLR::Dictionary_entries);
      const int  count    = *reinterpret_cast<const int*>(dictBase + Offsets::CLR::Dictionary_count);
      if (!IsValidPtr(entries) || count <= 0 || count > 50000)
        return false;

      DictLayoutCache layout{};
      if (!ResolveDictLayout(entries, layout))
        return false;

      int targetFieldOff = layout.valueOffset;
      if (valueStructClass && structFieldName) {
        const int rawFieldOff = IL2CPP::Class::Utils::GetFieldOffset(valueStructClass, structFieldName);
        if (rawFieldOff < layout.entryBase)
          return false;
        targetFieldOff += (rawFieldOff - layout.entryBase);
      }

      if (targetFieldOff < 0 || targetFieldOff + static_cast<int>(sizeof(int32_t)) > layout.stride)
        return false;

      const auto entriesBase = reinterpret_cast<uintptr_t>(entries);
      const int  arrLen      = *reinterpret_cast<const int*>(entriesBase + Offsets::CLR::Entries_length);
      const int  limit       = std::min(count, arrLen);
      const auto dataStart   = entriesBase + Offsets::CLR::Entries_data;

      for (int i = 0; i < limit; ++i) {
        const uintptr_t entryAddr = dataStart + static_cast<uintptr_t>(i) * static_cast<uintptr_t>(layout.stride);
        const int32_t   hashCode  = *reinterpret_cast<const int32_t*>(entryAddr + Offsets::CLR::Entry_hashCode);
        if (hashCode < 0)
          continue;

        if (isDynamic)
          ZeroDynamicInt(dynKind, dynRoot, entryAddr + static_cast<uintptr_t>(targetFieldOff));
        else
          ZeroPermInt(entryAddr + static_cast<uintptr_t>(targetFieldOff));
      }
      return true;
    }

    void PatchLimitActivityUnitList(void* listObj, DynamicRootKind kind, void* rootObj)
    {
      if (!IsValidPtr(listObj) || s_OffLimitUnitCost < 0)
        return;

      const auto listBase = reinterpret_cast<uintptr_t>(listObj);
      const int  size     = *reinterpret_cast<const int*>(listBase + Offsets::CLR::List_size);
      if (size <= 0 || size > 1000)
        return;

      void* items = *reinterpret_cast<void**>(listBase + Offsets::CLR::List_items);
      if (!IsValidPtr(items))
        return;

      const auto itemsBase = reinterpret_cast<uintptr_t>(items);
      const int  arrLen    = *reinterpret_cast<const int*>(itemsBase + Offsets::CLR::Array_length);
      const int  count     = std::min(size, arrLen);
      auto**     units     = reinterpret_cast<void**>(itemsBase + Offsets::CLR::Array_data);

      for (int i = 0; i < count; ++i) {
        if (!IsValidPtr(units[i]))
          continue;
        ZeroDynamicInt(kind, rootObj, reinterpret_cast<uintptr_t>(units[i]) + s_OffLimitUnitCost);
      }
    }

    void PatchLimitActivityPackage(void* pkgObj, DynamicRootKind kind, void* rootObj)
    {
      if (!IsValidPtr(pkgObj) || s_OffLimitPkgData < 0)
        return;

      const auto pkgBase = reinterpret_cast<uintptr_t>(pkgObj);
      void*      data    = *reinterpret_cast<void**>(pkgBase + s_OffLimitPkgData);
      PatchLimitActivityUnitList(data, kind, rootObj);

      if (s_OffLimitPkgExchangeData >= 0) {
        void* exData = *reinterpret_cast<void**>(pkgBase + s_OffLimitPkgExchangeData);
        PatchLimitActivityUnitList(exData, kind, rootObj);
      }
    }

    bool PatchPermIntArray(void* arrObj, int maxLen = 256)
    {
      if (!IsValidPtr(arrObj))
        return false;

      const auto arrBase = reinterpret_cast<uintptr_t>(arrObj);
      const int  arrLen  = *reinterpret_cast<const int*>(arrBase + Offsets::CLR::Array_length);
      if (arrLen <= 0 || arrLen > maxLen)
        return false;

      const uintptr_t dataStart = arrBase + Offsets::CLR::Array_data;
      for (int i = 0; i < arrLen; ++i)
        ZeroPermInt(dataStart + static_cast<uintptr_t>(i) * sizeof(int32_t));
      return true;
    }

    bool PatchMythicDivinityTree(void* treeObj)
    {
      if (
        !IsValidPtr(treeObj) || s_OffMythicTreeNodes < 0 || s_OffMythicNodeCost < 0 || s_OffMythicCostSoul < 0
        || s_OffMythicCostBlue < 0 || s_OffMythicCostRed < 0
      ) {
        return false;
      }

      void* nodesArr = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(treeObj) + s_OffMythicTreeNodes);
      if (!IsValidPtr(nodesArr))
        return false;

      const auto arrBase = reinterpret_cast<uintptr_t>(nodesArr);
      const int  arrLen  = *reinterpret_cast<const int*>(arrBase + Offsets::CLR::Array_length);
      if (arrLen <= 0 || arrLen > 1024)
        return false;

      auto** nodes = reinterpret_cast<void**>(arrBase + Offsets::CLR::Array_data);
      for (int i = 0; i < arrLen; ++i) {
        void* nodeObj = nodes[i];
        if (!IsValidPtr(nodeObj))
          continue;

        const uintptr_t costBase = reinterpret_cast<uintptr_t>(nodeObj) + static_cast<uintptr_t>(s_OffMythicNodeCost);
        ZeroPermInt(costBase + static_cast<uintptr_t>(s_OffMythicCostSoul));
        ZeroPermInt(costBase + static_cast<uintptr_t>(s_OffMythicCostBlue));
        ZeroPermInt(costBase + static_cast<uintptr_t>(s_OffMythicCostRed));
      }
      return true;
    }

    void PatchPermanentTables()
    {
      // 1. ProductData (SoulStone / BlueStone / RedStone items ONLY — RealMoney/IAP untouched)
      if (s_ProductDataClass) {
        // Trigger lazy getters once on the main thread (also initializes ProductData .cctor)
        if (!s_DoneProductJew && s_GetJewPackageMethod) {
          Unity::il2cppObject* exc = nullptr;
          Unity::il2cppObject* res = IL2CPP::Class::Utils::RuntimeInvoke(s_GetJewPackageMethod, nullptr, nullptr, &exc);
          if (!exc && IsValidPtr(res) && PatchJewPackageList(res))
            s_DoneProductJew = true;
        }
        if (!s_DoneProductMainSkill && s_GetHeroMainSkillMethod) {
          Unity::il2cppObject* exc = nullptr;
          Unity::il2cppObject* res =
            IL2CPP::Class::Utils::RuntimeInvoke(s_GetHeroMainSkillMethod, nullptr, nullptr, &exc);
          if (!exc && IsValidPtr(res) && PatchEnumDictOfPriceLists(res))
            s_DoneProductMainSkill = true;
        }
        if (!s_DoneProductHeroStyle && s_GetHeroStyleMethod) {
          Unity::il2cppObject* exc = nullptr;
          Unity::il2cppObject* res = IL2CPP::Class::Utils::RuntimeInvoke(s_GetHeroStyleMethod, nullptr, nullptr, &exc);
          if (!exc && IsValidPtr(res) && PatchEnumDictOfPriceLists(res))
            s_DoneProductHeroStyle = true;
        }
        if (!s_DoneProductHero) {
          void* heroDict = IL2CPP::Class::Utils::GetStaticField(s_ProductDataClass, "GoodsDatas_Hero");
          if (PatchEnumDictOfPriceLists(heroDict))
            s_DoneProductHero = true;
        }
        if (!s_DoneProductSkin) {
          void* skinDict = IL2CPP::Class::Utils::GetStaticField(s_ProductDataClass, "GoodsData_HeroSkin");
          if (PatchEnumDictOfPriceLists(skinDict))
            s_DoneProductSkin = true;
        }
        if (!s_DoneProductStyleDef) {
          void* styleList = IL2CPP::Class::Utils::GetStaticField(s_ProductDataClass, "HeroStyleProductPrice");
          if (IsValidPtr(styleList)) {
            PatchProductPriceList(styleList);
            s_DoneProductStyleDef = true;
          }
        }
      }

      // 2. DataManager permanent config dictionaries
      if (s_DataManagerClass) {
        if (!s_DonePriceConfigDic && s_ProductPriceConfigClass) {
          void* dic = IL2CPP::Class::Utils::GetStaticField(s_DataManagerClass, "ProductPriceConfigData");
          if (
            PatchDictIntValue(
              dic, false, DynamicRootKind::SeasonCoinCachedPackage, nullptr, s_ProductPriceConfigClass,
              "<Price>k__BackingField"
            )
          ) {
            s_DonePriceConfigDic = true;
          }
        }
        if (!s_DoneNpcSkinDic && s_NpcSkinConfigClass) {
          void* dic = IL2CPP::Class::Utils::GetStaticField(s_DataManagerClass, "NPCSkinConfigData");
          if (
            PatchDictIntValue(
              dic, false, DynamicRootKind::SeasonCoinCachedPackage, nullptr, s_NpcSkinConfigClass,
              "<Cost>k__BackingField"
            )
          ) {
            s_DoneNpcSkinDic = true;
          }
        }
        if (!s_DoneBartendFormulaDic && s_BartendFormulaClass) {
          void* dic = IL2CPP::Class::Utils::GetStaticField(s_DataManagerClass, "BartendFormulaData");
          if (
            PatchDictIntValue(
              dic, false, DynamicRootKind::SeasonCoinCachedPackage, nullptr, s_BartendFormulaClass,
              "<Cost>k__BackingField"
            )
          ) {
            s_DoneBartendFormulaDic = true;
          }
        }
        if (!s_DoneBartendMatDic && s_BartendMaterialClass) {
          void* dic = IL2CPP::Class::Utils::GetStaticField(s_DataManagerClass, "BartendMaterialData");
          if (
            PatchDictIntValue(
              dic, false, DynamicRootKind::SeasonCoinCachedPackage, nullptr, s_BartendMaterialClass,
              "<CostDiamond>k__BackingField"
            )
          ) {
            s_DoneBartendMatDic = true;
          }
        }
      }

      // 3. Garden seed prices (PlantSeedUI / PlantSeedUIQuick)
      if (!s_DonePlantSeedDic && s_PlantSeedUIClass) {
        void* dic = IL2CPP::Class::Utils::GetStaticField(s_PlantSeedUIClass, "seedPrices");
        if (PatchDictIntValue(dic, false, DynamicRootKind::SeasonCoinCachedPackage, nullptr, nullptr, nullptr))
          s_DonePlantSeedDic = true;
      }
      if (!s_DonePlantSeedQuickDic && s_PlantSeedUIQuickClass) {
        void* dic = IL2CPP::Class::Utils::GetStaticField(s_PlantSeedUIQuickClass, "seedPrices");
        if (PatchDictIntValue(dic, false, DynamicRootKind::SeasonCoinCachedPackage, nullptr, nullptr, nullptr))
          s_DonePlantSeedQuickDic = true;
      }

      // 4. Season Coin Exchange default entries (struct array)
      if (!s_DoneSeasonDefaultArr && s_SeasonExchangeCfgClass) {
        void* entriesArr = IL2CPP::Class::Utils::GetStaticField(s_SeasonExchangeCfgClass, "DefaultExchangeEntries");
        if (IsValidPtr(entriesArr)) {
          Unity::il2cppClass* arrClass  = IL2CPP::Class::Utils::GetObjectClass(entriesArr);
          Unity::il2cppClass* elemClass = arrClass ? IL2CPP::Class::Utils::GetElementClass(arrClass) : nullptr;
          const int           stride    = arrClass ? IL2CPP::Class::Utils::GetArrayElementSize(arrClass) : -1;
          const int           rawBase = elemClass ? IL2CPP::Class::Utils::GetFieldOffset(elemClass, "_archiveId") : -1;
          const int rawCostOff = elemClass ? IL2CPP::Class::Utils::GetFieldOffset(elemClass, "_exchangePerCost") : -1;
          const int costOff    = (rawBase >= 0 && rawCostOff >= rawBase) ? (rawCostOff - rawBase) : -1;

          if (stride > 0 && costOff >= 0 && costOff + static_cast<int>(sizeof(int32_t)) <= stride) {
            const auto arrBase   = reinterpret_cast<uintptr_t>(entriesArr);
            const int  len       = *reinterpret_cast<const int*>(arrBase + Offsets::CLR::Array_length);
            const auto dataStart = arrBase + Offsets::CLR::Array_data;
            if (len > 0 && len <= 1000) {
              for (int i = 0; i < len; ++i) {
                ZeroPermInt(
                  dataStart + static_cast<uintptr_t>(i) * static_cast<uintptr_t>(stride)
                  + static_cast<uintptr_t>(costOff)
                );
              }
              s_DoneSeasonDefaultArr = true;
            }
          }
        }
      }

      // 5. Normal / Asura Hero Level-Up costs (LevelAbilityEx.UpgradeResources)
      if (!s_DoneHeroLevelUpArr && s_LevelAbilityExClass) {
        void* arr = IL2CPP::Class::Utils::GetStaticField(s_LevelAbilityExClass, "UpgradeResources");
        if (!IsValidPtr(arr) && s_HeroLevelUpCostMethod) {
          int32_t              idx       = 0;
          void*                params[1] = {&idx};
          Unity::il2cppObject* exc       = nullptr;
          IL2CPP::Class::Utils::RuntimeInvoke(s_HeroLevelUpCostMethod, nullptr, params, &exc);
          arr = IL2CPP::Class::Utils::GetStaticField(s_LevelAbilityExClass, "UpgradeResources");
        }
        if (PatchPermIntArray(arr, 128))
          s_DoneHeroLevelUpArr = true;
      }

      // 6. Naga Hero Chakra / Naga Power upgrade costs (NagaPowerEx.UpgradeResources)
      if (!s_DoneNagaUpgradeArr && s_NagaPowerExClass) {
        void* arr = IL2CPP::Class::Utils::GetStaticField(s_NagaPowerExClass, "UpgradeResources");
        if (!IsValidPtr(arr) && s_NagaUpgradeCostMethod) {
          int32_t              idx       = 0;
          void*                params[1] = {&idx};
          Unity::il2cppObject* exc       = nullptr;
          IL2CPP::Class::Utils::RuntimeInvoke(s_NagaUpgradeCostMethod, nullptr, params, &exc);
          arr = IL2CPP::Class::Utils::GetStaticField(s_NagaPowerExClass, "UpgradeResources");
        }
        if (PatchPermIntArray(arr, 128))
          s_DoneNagaUpgradeArr = true;
      }

      // 7. Mythic Hero Divinity fallback tree (MythicDivinityConfig.BrunhildFallbackTree)
      if (!s_DoneMythicFallbackTree && s_MythicDivinityConfigClass) {
        void* fallbackTree = IL2CPP::Class::Utils::GetStaticField(s_MythicDivinityConfigClass, "BrunhildFallbackTree");
        if (PatchMythicDivinityTree(fallbackTree))
          s_DoneMythicFallbackTree = true;
      }

      // 8. Power of Asura scheme reset cost (AsuraPowerUI.resetRedStonePrice)
      if (!s_DoneAsuraResetPrice && s_AsuraPowerUIClass) {
        const int32_t curPrice = static_cast<int32_t>(
          reinterpret_cast<uintptr_t>(IL2CPP::Class::Utils::GetStaticField(s_AsuraPowerUIClass, "resetRedStonePrice"))
        );
        if (curPrice > 0) {
          if (!s_HasAsuraResetPriceBackup) {
            s_OrigAsuraResetPrice      = curPrice;
            s_HasAsuraResetPriceBackup = true;
          }
          int32_t zero = 0;
          IL2CPP::Class::Utils::SetStaticField(s_AsuraPowerUIClass, "resetRedStonePrice", &zero);
          s_DoneAsuraResetPrice = true;
        }
      }
    }

    void PatchDynamicShops()
    {
      // 1. Season Coin cached LimitActivityPackage
      if (s_SeasonExchangeCfgClass) {
        void* cachedPkg = IL2CPP::Class::Utils::GetStaticField(s_SeasonExchangeCfgClass, "_cachedPackage");
        if (IsValidPtr(cachedPkg) && cachedPkg != s_LastSeasonCachedPkg) {
          PatchLimitActivityPackage(cachedPkg, DynamicRootKind::SeasonCoinCachedPackage, cachedPkg);
          s_LastSeasonCachedPkg = cachedPkg;
        }
      }

      // 2. LimitTimeActivityUI (Season Coin & Holiday Exchange Shops — excludes _moyeProducts)
      if (s_LimitTimeActivityUIClass) {
        void* ui = IL2CPP::Class::Utils::GetStaticField(s_LimitTimeActivityUIClass, "__singleton");
        if (IsValidPtr(ui)) {
          const auto uiBase = reinterpret_cast<uintptr_t>(ui);
          void*      curPkg =
            (s_OffLimitUICurrentData >= 0) ? *reinterpret_cast<void**>(uiBase + s_OffLimitUICurrentData) : nullptr;

          if (ui != s_LastLimitTimeUI) {
            const int pkgOffsets[5] = {
              s_OffLimitUIChristmas, s_OffLimitUISpring,     s_OffLimitUIAnniversary,
              s_OffLimitUIHalloween, s_OffLimitUISeasonCoin,
            };
            for (int off : pkgOffsets) {
              if (off >= 0) {
                void* pkg = *reinterpret_cast<void**>(uiBase + off);
                PatchLimitActivityPackage(pkg, DynamicRootKind::LimitTimeActivitySingleton, ui);
              }
            }
            s_LastLimitTimeUI     = ui;
            s_LastLimitCurrentPkg = nullptr;
          }

          if (IsValidPtr(curPkg) && curPkg != s_LastLimitCurrentPkg) {
            PatchLimitActivityPackage(curPkg, DynamicRootKind::LimitTimeActivitySingleton, ui);
            s_LastLimitCurrentPkg = curPkg;
          }
        }
        else {
          s_LastLimitTimeUI     = nullptr;
          s_LastLimitCurrentPkg = nullptr;
        }
      }

      // 3. SkinFragmentLimitTimeActivityUI
      if (s_SkinFragActivityUIClass && s_OffSkinFragUIProducts >= 0) {
        void* ui = IL2CPP::Class::Utils::GetStaticField(s_SkinFragActivityUIClass, "_singleton");
        if (IsValidPtr(ui)) {
          void* pkg = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(ui) + s_OffSkinFragUIProducts);
          if (IsValidPtr(pkg)) {
            const auto pkgBase = reinterpret_cast<uintptr_t>(pkg);
            if (ui != s_LastSkinFragUI && s_OffSkinFragPkgData >= 0 && s_OffSkinFragUnitCost >= 0) {
              void* listObj = *reinterpret_cast<void**>(pkgBase + s_OffSkinFragPkgData);
              if (IsValidPtr(listObj)) {
                const auto listBase = reinterpret_cast<uintptr_t>(listObj);
                const int  size     = *reinterpret_cast<const int*>(listBase + Offsets::CLR::List_size);
                void*      items    = *reinterpret_cast<void**>(listBase + Offsets::CLR::List_items);
                if (size > 0 && size <= 1000 && IsValidPtr(items)) {
                  const auto itemsBase = reinterpret_cast<uintptr_t>(items);
                  const int  arrLen    = *reinterpret_cast<const int*>(itemsBase + Offsets::CLR::Array_length);
                  const int  count     = std::min(size, arrLen);
                  auto**     units     = reinterpret_cast<void**>(itemsBase + Offsets::CLR::Array_data);
                  for (int i = 0; i < count; ++i) {
                    if (IsValidPtr(units[i])) {
                      ZeroDynamicInt(
                        DynamicRootKind::SkinFragmentActivitySingleton, ui,
                        reinterpret_cast<uintptr_t>(units[i]) + s_OffSkinFragUnitCost
                      );
                    }
                  }
                }
              }
              s_LastSkinFragUI      = ui;
              s_LastSkinFragCostDic = nullptr;
            }

            if (s_OffSkinFragPkgCostDic >= 0) {
              void* costDic = *reinterpret_cast<void**>(pkgBase + s_OffSkinFragPkgCostDic);
              if (IsValidPtr(costDic) && costDic != s_LastSkinFragCostDic) {
                if (
                  PatchDictIntValue(costDic, true, DynamicRootKind::SkinFragmentActivitySingleton, ui, nullptr, nullptr)
                ) {
                  s_LastSkinFragCostDic = costDic;
                }
              }
            }
          }
        }
        else {
          s_LastSkinFragUI      = nullptr;
          s_LastSkinFragCostDic = nullptr;
        }
      }

      // 4. FlowerbedUnlockUI (Garden plot unlock price — overwritten on each Open())
      if (s_FlowerbedUnlockUIClass && s_OffFlowerbedUnlockPrice >= 0) {
        void* ui = IL2CPP::Class::Utils::GetStaticField(s_FlowerbedUnlockUIClass, "_singleton");
        if (IsUnityObjectAlive(ui)) {
          ZeroDynamicInt(
            DynamicRootKind::FlowerbedUnlockSingleton, ui, reinterpret_cast<uintptr_t>(ui) + s_OffFlowerbedUnlockPrice
          );
        }
      }

      // 5. MythicDivinityConfig.TreeCache (lazily loaded per Mythic hero)
      if (s_MythicDivinityConfigClass) {
        void* treeCache = IL2CPP::Class::Utils::GetStaticField(s_MythicDivinityConfigClass, "TreeCache");
        if (IsValidPtr(treeCache)) {
          const auto dictBase = reinterpret_cast<uintptr_t>(treeCache);
          void*      entries  = *reinterpret_cast<void**>(dictBase + Offsets::CLR::Dictionary_entries);
          const int  count    = *reinterpret_cast<const int*>(dictBase + Offsets::CLR::Dictionary_count);
          if (
            IsValidPtr(entries) && count > 0 && count <= 256
            && (entries != s_LastMythicTreeEntries || count != s_LastMythicTreeCount)
          ) {
            DictLayoutCache layout{};
            if (
              ResolveDictLayout(entries, layout)
              && layout.valueOffset + static_cast<int>(sizeof(void*)) <= layout.stride
            ) {
              const auto entriesBase = reinterpret_cast<uintptr_t>(entries);
              const int  arrLen      = *reinterpret_cast<const int*>(entriesBase + Offsets::CLR::Entries_length);
              const int  limit       = std::min(count, arrLen);
              const auto dataStart   = entriesBase + Offsets::CLR::Entries_data;

              for (int i = 0; i < limit; ++i) {
                const uintptr_t entryAddr =
                  dataStart + static_cast<uintptr_t>(i) * static_cast<uintptr_t>(layout.stride);
                const int32_t hashCode = *reinterpret_cast<const int32_t*>(entryAddr + Offsets::CLR::Entry_hashCode);
                if (hashCode < 0)
                  continue;

                void* treeObj = *reinterpret_cast<void**>(entryAddr + static_cast<uintptr_t>(layout.valueOffset));
                PatchMythicDivinityTree(treeObj);
              }

              s_LastMythicTreeEntries = entries;
              s_LastMythicTreeCount   = count;
            }
          }
        }
      }

      // 6. CommonCostUI (Power of Asura extra scheme unlock & Bookrack Ban scheme unlock — overwritten on each Open())
      if (s_CommonCostUIClass && s_OffCommonCostCurrentCost >= 0) {
        void* ui = IL2CPP::Class::Utils::GetStaticField(s_CommonCostUIClass, "_singleton");
        if (IsUnityObjectAlive(ui)) {
          ZeroDynamicInt(
            DynamicRootKind::CommonCostSingleton, ui, reinterpret_cast<uintptr_t>(ui) + s_OffCommonCostCurrentCost
          );
        }
      }
    }

    void ApplyAll()
    {
      EnsureResolved();
      PatchPermanentTables();
      PatchDynamicShops();
    }

    void RestoreAll()
    {
      for (const FloatBackup& b : s_PermFloatBackups) {
        if (b.address >= 0x10000) {
          auto* ptr = reinterpret_cast<float*>(b.address);
          if (*ptr != b.original)
            *ptr = b.original;
        }
      }

      for (const IntBackup& b : s_PermIntBackups) {
        if (b.address >= 0x10000) {
          auto* ptr = reinterpret_cast<int32_t*>(b.address);
          if (*ptr != b.original)
            *ptr = b.original;
        }
      }

      for (const DynamicIntBackup& b : s_DynIntBackups) {
        if (b.address < 0x10000 || !IsValidPtr(b.rootObj))
          continue;
        if (GetLiveDynamicRoot(b.rootKind) != b.rootObj)
          continue;
        if (
          (b.rootKind == DynamicRootKind::FlowerbedUnlockSingleton
           || b.rootKind == DynamicRootKind::CommonCostSingleton)
          && !IsUnityObjectAlive(b.rootObj)
        ) {
          continue;
        }
        auto* ptr = reinterpret_cast<int32_t*>(b.address);
        if (*ptr != b.original)
          *ptr = b.original;
      }

      if (s_HasAsuraResetPriceBackup && s_AsuraPowerUIClass) {
        IL2CPP::Class::Utils::SetStaticField(s_AsuraPowerUIClass, "resetRedStonePrice", &s_OrigAsuraResetPrice);
        s_HasAsuraResetPriceBackup = false;
      }

      s_PermFloatBackups.clear();
      s_PermIntBackups.clear();
      s_DynIntBackups.clear();
      s_PatchedAddrs.clear();
      ResetScanFlags();
      s_Applied = false;
    }

    float __fastcall hkGetUnscaledTime(const void* method)
    {
      const float now      = oGetUnscaledTime ? oGetUnscaledTime(method) : 0.0f;
      const bool  wantFree = Menu::Config.bFreeStore;

      // Fast-path: zero lock or memory overhead when disabled and already restored.
      if (!wantFree && !s_Applied)
        return now;

      if (s_InHook)
        return now;

      std::unique_lock<std::mutex> lock(s_StateMutex, std::try_to_lock);
      if (!lock.owns_lock())
        return now;

      s_InHook = true;
      if (wantFree) {
        if (!s_Applied || now < s_LastScanTime || (now - s_LastScanTime) >= kDynamicRescanIntervalSec) {
          ApplyAll();
          s_Applied      = true;
          s_LastScanTime = now;
        }
      }
      else if (s_Applied) {
        RestoreAll();
      }
      s_InHook = false;

      return now;
    }
  }  // namespace

  void Initialize()
  {
    if (void* target = IL2CPP::ResolveUnityMethod("UnityEngine.Time", "get_unscaledTime", 0)) {
      if (
        MH_CreateHook(target, reinterpret_cast<void*>(&hkGetUnscaledTime), reinterpret_cast<void**>(&oGetUnscaledTime))
        == MH_OK
      ) {
        MH_EnableHook(target);
        s_HookTarget = target;
      }
    }
  }

  void Uninitialize()
  {
    if (s_HookTarget) {
      MH_DisableHook(s_HookTarget);
      MH_RemoveHook(s_HookTarget);
      s_HookTarget = nullptr;
    }

    std::lock_guard<std::mutex> lock(s_StateMutex);
    if (s_Applied)
      RestoreAll();
  }
}  // namespace Features::Economy::FreeStore
