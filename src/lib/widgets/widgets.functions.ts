import { createServerFn } from "@tanstack/react-start";
import { z } from "zod";

import { widgetConfigSchema } from "./catalog";
import { lotteryDurationMs } from "./lottery";

const saveSchema = z.object({
  assetId: z.string().uuid().optional(),
  name: z.string().trim().min(1, "Informe um nome").max(160),
  config: widgetConfigSchema,
});

/**
 * Creates or updates an information widget. Widgets live in the same library as
 * files (kind "widget") and are always scoped to the caller's organization.
 */
export const saveWidgetAsset = createServerFn({ method: "POST" })
  .inputValidator((input: unknown) => saveSchema.parse(input))
  .handler(async ({ data }) => {
    const { getDb, schema, isDatabaseConfigured } = await import("@/lib/db/index.server");
    if (!isDatabaseConfigured()) throw new Error("Banco de dados não configurado.");

    const { requireUser } = await import("@/lib/auth/session.server");
    const { and, eq, inArray, sql } = await import("drizzle-orm");
    const user = await requireUser();
    const db = getDb();
    if (data.assetId) {
      const [ownedAsset] = await db
        .select({ id: schema.mediaAssets.id })
        .from(schema.mediaAssets)
        .where(
          and(
            eq(schema.mediaAssets.id, data.assetId),
            eq(schema.mediaAssets.organizationId, user.organizationId),
            eq(schema.mediaAssets.kind, "widget"),
          ),
        )
        .limit(1);
      if (!ownedAsset) throw new Error("Widget não encontrado nesta empresa.");

      const durationMs =
        data.config.type === "lottery" ? lotteryDurationMs(data.config) : undefined;
      await db.transaction(async (tx) => {
        await tx
          .update(schema.mediaAssets)
          .set({
            name: data.name,
            widgetType: data.config.type,
            widgetConfig: data.config,
            ...(durationMs ? { durationMs } : {}),
          })
          .where(
            and(
              eq(schema.mediaAssets.id, ownedAsset.id),
              eq(schema.mediaAssets.organizationId, user.organizationId),
              eq(schema.mediaAssets.kind, "widget"),
            ),
          );

        const ownedPlaylists = await tx
          .selectDistinct({ playlistId: schema.playlistItems.playlistId })
          .from(schema.playlistItems)
          .innerJoin(schema.playlists, eq(schema.playlists.id, schema.playlistItems.playlistId))
          .where(
            and(
              eq(schema.playlistItems.mediaAssetId, ownedAsset.id),
              eq(schema.playlists.organizationId, user.organizationId),
            ),
          );
        const playlistIds = ownedPlaylists.map((row) => row.playlistId);
        if (durationMs && playlistIds.length) {
          await tx
            .update(schema.playlistItems)
            .set({ durationMs })
            .where(
              and(
                eq(schema.playlistItems.mediaAssetId, ownedAsset.id),
                inArray(schema.playlistItems.playlistId, playlistIds),
              ),
            );
        }
        if (playlistIds.length) {
          await tx
            .update(schema.playlists)
            .set({ revision: sql`${schema.playlists.revision} + 1`, updatedAt: new Date() })
            .where(
              and(
                inArray(schema.playlists.id, playlistIds),
                eq(schema.playlists.organizationId, user.organizationId),
              ),
            );
        }
      });
      const { notifyOrganization } = await import("@/lib/player/realtime.server");
      notifyOrganization(user.organizationId);
      return { id: ownedAsset.id };
    }

    const inserted = await db
      .insert(schema.mediaAssets)
      .values({
        organizationId: user.organizationId,
        name: data.name,
        kind: "widget",
        status: "ready",
        widgetType: data.config.type,
        widgetConfig: data.config,
        durationMs: data.config.type === "lottery" ? lotteryDurationMs(data.config) : undefined,
        createdBy: user.id,
      })
      .returning({ id: schema.mediaAssets.id });

    return { id: inserted[0]!.id };
  });
