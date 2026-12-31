import { createServerFn } from "@tanstack/react-start";
import { z } from "zod";

import { requirePlatformAdmin } from "@/lib/admin/admin-auth.server";
import { getDb, schema } from "@/lib/db/index.server";
import { NEWS_FEED_IDS, widgetConfigSchema } from "@/lib/widgets/catalog";
import {
  PLATFORM_WIDGET_SETTINGS_KEY,
  PLATFORM_WIDGET_TYPES,
  isPlatformWidgetType,
  readPlatformWidgetSettings,
  type PlatformWidgetSettings,
  type PlatformWidgetType,
} from "@/lib/widgets/platform-widgets.server";

const savePlatformWidgetSchema = z.object({
  type: z.enum(PLATFORM_WIDGET_TYPES),
  active: z.boolean(),
  name: z.string().trim().min(1).max(160),
  config: widgetConfigSchema,
  availableNewsFeedIds: z
    .array(z.enum(NEWS_FEED_IDS as [string, ...string[]]))
    .min(1)
    .max(NEWS_FEED_IDS.length)
    .optional(),
});

export const fetchPlatformWidgetsAdmin = createServerFn({ method: "GET" }).handler(async () => {
  await requirePlatformAdmin();
  return readPlatformWidgetSettings();
});

export const savePlatformWidgetAdmin = createServerFn({ method: "POST" })
  .inputValidator((input: unknown) => savePlatformWidgetSchema.parse(input))
  .handler(async ({ data }) => {
    await requirePlatformAdmin();
    if (data.config.type !== data.type || !isPlatformWidgetType(data.config.type)) {
      throw new Error("O tipo da configuração não corresponde ao widget selecionado.");
    }

    const db = getDb();
    const current = await readPlatformWidgetSettings();
    const updatedEntry =
      data.type === "news"
        ? {
            active: data.active,
            name: data.name,
            config: data.config,
            availableNewsFeedIds: data.availableNewsFeedIds ?? current.news.availableNewsFeedIds,
          }
        : { active: data.active, name: data.name, config: data.config };
    const next = {
      ...current,
      [data.type]: updatedEntry,
    } as PlatformWidgetSettings;

    // This is a template for future tenant-owned widgets. Existing widget
    // assets are deliberately not touched, so one account's layout or colors
    // can never propagate into another account.
    await db
      .insert(schema.platformSettings)
      .values({ key: PLATFORM_WIDGET_SETTINGS_KEY, value: next, updatedAt: new Date() })
      .onConflictDoUpdate({
        target: schema.platformSettings.key,
        set: { value: next, updatedAt: new Date() },
      });

    return next[data.type as PlatformWidgetType];
  });
