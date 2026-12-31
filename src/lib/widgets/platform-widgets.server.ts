import { eq } from "drizzle-orm";
import { z } from "zod";

import { getDb, schema } from "@/lib/db/index.server";
import {
  NEWS_FEED_IDS,
  getWidgetDefinition,
  widgetConfigSchema,
  type WidgetConfig,
} from "@/lib/widgets/catalog";
import { lotteryDurationMs } from "@/lib/widgets/lottery";
import {
  PLATFORM_WIDGET_SETTINGS_KEY,
  PLATFORM_WIDGET_TAG,
  PLATFORM_WIDGET_TYPES,
} from "@/lib/widgets/platform-widgets";

export {
  PLATFORM_WIDGET_SETTINGS_KEY,
  PLATFORM_WIDGET_TAG,
  PLATFORM_WIDGET_TYPES,
  isPlatformWidgetType,
  type PlatformWidgetType,
} from "@/lib/widgets/platform-widgets";

const platformWidgetEntrySchema = z.object({
  active: z.boolean(),
  name: z.string().trim().min(1).max(160),
  config: widgetConfigSchema,
});

const platformNewsWidgetEntrySchema = platformWidgetEntrySchema.extend({
  availableNewsFeedIds: z
    .array(z.enum(NEWS_FEED_IDS as [string, ...string[]]))
    .min(1)
    .max(NEWS_FEED_IDS.length)
    .default([...NEWS_FEED_IDS]),
});

export const platformWidgetSettingsSchema = z.object({
  currency: platformWidgetEntrySchema.refine((entry) => entry.config.type === "currency"),
  news: platformNewsWidgetEntrySchema.refine((entry) => entry.config.type === "news"),
  lottery: platformWidgetEntrySchema.refine((entry) => entry.config.type === "lottery"),
});

export type PlatformWidgetSettings = z.infer<typeof platformWidgetSettingsSchema>;

export function defaultPlatformWidgetSettings(): PlatformWidgetSettings {
  return {
    currency: {
      active: true,
      name: getWidgetDefinition("currency").label,
      config: getWidgetDefinition("currency").defaultConfig,
    },
    news: {
      active: true,
      name: getWidgetDefinition("news").label,
      config: getWidgetDefinition("news").defaultConfig,
      availableNewsFeedIds: [...NEWS_FEED_IDS],
    },
    lottery: {
      active: true,
      name: getWidgetDefinition("lottery").label,
      config: getWidgetDefinition("lottery").defaultConfig,
    },
  };
}

export function platformWidgetDuration(config: WidgetConfig): number | null {
  if (config.type === "lottery") return lotteryDurationMs(config);
  if (config.type === "news" && config.oneAtATime) {
    return config.headlines * config.rotateSeconds * 1000;
  }
  return null;
}

export function mergePlatformWidgetConfig(
  type: (typeof PLATFORM_WIDGET_TYPES)[number],
  desired: PlatformWidgetSettings[(typeof PLATFORM_WIDGET_TYPES)[number]],
  current: unknown,
): WidgetConfig {
  const local = widgetConfigSchema.safeParse(current);
  if (type === "currency" && desired.config.type === "currency") {
    const localCurrency = local.success && local.data.type === "currency" ? local.data : null;
    const selected = localCurrency
      ? localCurrency.pairs.filter(
          (pair) => desired.config.type === "currency" && desired.config.pairs.includes(pair),
        )
      : [];
    return {
      ...desired.config,
      ...(localCurrency ?? {}),
      pairs: selected.length ? selected : desired.config.pairs,
    };
  }
  if (type === "lottery" && desired.config.type === "lottery") {
    const localLottery = local.success && local.data.type === "lottery" ? local.data : null;
    const selected = localLottery
      ? localLottery.gameIds.filter(
          (gameId) => desired.config.type === "lottery" && desired.config.gameIds.includes(gameId),
        )
      : [];
    return {
      ...desired.config,
      ...(localLottery ?? {}),
      gameIds: selected.length ? selected : desired.config.gameIds,
    };
  }
  if (type === "news" && desired.config.type === "news") {
    const available =
      "availableNewsFeedIds" in desired ? desired.availableNewsFeedIds : [...NEWS_FEED_IDS];
    const localNews = local.success && local.data.type === "news" ? local.data : null;
    const keepLocalFeed =
      Boolean(localNews) &&
      (!NEWS_FEED_IDS.includes(localNews.feedId as (typeof NEWS_FEED_IDS)[number]) ||
        available.includes(localNews.feedId as (typeof NEWS_FEED_IDS)[number]));
    return {
      ...desired.config,
      ...(localNews && keepLocalFeed ? localNews : {}),
      feedId: localNews && keepLocalFeed ? localNews.feedId : desired.config.feedId,
    };
  }
  return desired.config;
}
export async function readPlatformWidgetSettings(): Promise<PlatformWidgetSettings> {
  const [row] = await getDb()
    .select({ value: schema.platformSettings.value })
    .from(schema.platformSettings)
    .where(eq(schema.platformSettings.key, PLATFORM_WIDGET_SETTINGS_KEY))
    .limit(1);
  const parsed = platformWidgetSettingsSchema.safeParse(row?.value);
  return parsed.success ? parsed.data : defaultPlatformWidgetSettings();
}

/**
 * Materializes the active global widgets inside an organization so the current
 * playlist/media foreign keys remain tenant-scoped. Existing widgets of these
 * types are adopted instead of deleted, preserving every playlist reference.
 */
/**
 * Global widget settings are templates and availability rules only. Widget
 * instances are created and owned by each organization; never materialize or
 * synchronize a shared template into tenant libraries.
 */
export async function synchronizePlatformWidgetsForOrganization(_organizationId: string) {
  return readPlatformWidgetSettings();
}
