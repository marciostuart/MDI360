import { createFileRoute } from "@tanstack/react-router";
import { z } from "zod";

import {
  brandingVersionForOrganization,
  publicBrandingForOrganization,
  type PublicBrandingOrganization,
  type PublicBranding,
} from "@/lib/settings/public-branding.server";

const bodySchema = z
  .object({
    appVersion: z.string().trim().max(40).optional(),
    /** Epoch from the terminal; compared with the server clock for monitoring. */
    deviceClockMs: z.number().int().positive().optional(),
    playlistRevision: z.number().int().min(0).optional(),
    brandingVersion: z.string().trim().max(64).optional(),
  })
  .partial();

/**
 * Heartbeat + content sync for a paired TV. Authenticated by the device token,
 * never by a user session, and it only ever returns that device's own content.
 */
export const Route = createFileRoute("/api/public/player/sync")({
  server: {
    handlers: {
      POST: async ({ request }) => {
        try {
        const { recordTraffic } = await import("@/lib/admin/traffic.server");
        try {
          recordTraffic(0, 0);
        } catch {
          // Metrics must never break playback.
        }
        const { isDatabaseConfigured, getDb, schema } = await import("@/lib/db/index.server");
        if (!isDatabaseConfigured()) {
          return Response.json({ error: "Serviço indisponível." }, { status: 503 });
        }

        const { authenticateDevice } = await import("@/lib/player/player-auth.server");
        const device = await authenticateDevice(request);
        if (!device) return Response.json({ error: "Não autorizado." }, { status: 401 });

        let body: z.infer<typeof bodySchema> = {};
        try {
          body = bodySchema.parse(await request.json());
        } catch {
          body = {};
        }

        const { and, eq } = await import("drizzle-orm");
        const { playbackPlanRevision, resolvePlaybackPlanForDevice } = await import(
          "@/lib/player/schedule-resolver.server"
        );
        const db = getDb();

        const clockOffsetSeconds = body.deviceClockMs
          ? Math.round((body.deviceClockMs - Date.now()) / 1000)
          : null;
        // There is an existing persistent app-version field on every terminal.
        // Keep the human-readable version and attach the latest clock sample
        // without introducing a migration into the unrelated security worktree.
        const reportedAppVersion = body.appVersion
          ? `${body.appVersion.split("|clock=")[0]}${
              clockOffsetSeconds === null ? "" : `|clock=${clockOffsetSeconds}`
            }`.slice(0, 40)
          : undefined;

        await db
          .update(schema.devices)
          .set({
            lastSeenAt: new Date(),
            ...(reportedAppVersion ? { appVersion: reportedAppVersion } : {}),
          })
          .where(eq(schema.devices.id, device.id));

        let revision = 0;
        try {
          const { effectiveRevisionFor } = await import("@/lib/player/realtime.server");
          revision = await effectiveRevisionFor(device.id, device.organizationId);
        } catch {
          revision = 0;
        }
        const brandingRows = device.organizationId
          ? await db
              .select({
                id: schema.organizations.id,
                name: schema.organizations.name,
                brandApplicationId: schema.organizations.brandApplicationId,
                brandLogoKey: schema.organizations.brandLogoKey,
                brandIconKey: schema.organizations.brandIconKey,
                brandLoadingBackgroundKey: schema.organizations.brandLoadingBackgroundKey,
                brandEmptyBackgroundKey: schema.organizations.brandEmptyBackgroundKey,
                brandSplashText: schema.organizations.brandSplashText,
                brandWebsite: schema.organizations.brandWebsite,
                brandPhone: schema.organizations.brandPhone,
                brandColor: schema.organizations.brandColor,
                brandActivationStyle: schema.organizations.brandActivationStyle,
                billingEnabled: schema.organizations.billingEnabled,
                subscriptionStatus: schema.organizations.subscriptionStatus,
              })
              .from(schema.organizations)
              .where(eq(schema.organizations.id, device.organizationId))
              .limit(1)
          : [];
        const brandingOrg = brandingRows[0] ?? null;
        const brandingVersion = brandingOrg
          ? brandingVersionForOrganization(brandingOrg as PublicBrandingOrganization)
          : "";
        const brandingChanged = body.brandingVersion !== brandingVersion;
        const etag = `W/"mdi-${device.id}-${revision}-${brandingVersion}"`;
        // Older clients do not send brandingVersion; keep returning their full
        // response until they upgrade. New clients can use the cached ETag.
        if (
          body.brandingVersion !== undefined &&
          request.headers.get("if-none-match") === etag
        ) {
          return new Response(null, {
            status: 304,
            headers: { etag, "cache-control": "no-store" },
          });
        }

        const playbackPlan = await resolvePlaybackPlanForDevice(device.id);

        // Queue add-on: pending ticket calls for this screen, oldest first. The
        // player plays them one at a time, respecting each display time.
        const { queueCallStateForDevice } = await import("@/lib/queue/current-call.server");
        const { queueCallDeviceRevisionFor } = await import("@/lib/player/realtime.server");
        let queueCallTheme: Awaited<ReturnType<typeof queueCallStateForDevice>>["theme"] = null;
        let queueCalls: Awaited<ReturnType<typeof queueCallStateForDevice>>["calls"] = [];
        let queueRevision = 0;
        try {
          const queueState = await queueCallStateForDevice(device.id);
          queueCallTheme = queueState.theme;
          queueCalls = queueState.calls;
          queueRevision = queueCallDeviceRevisionFor(device.id);
        } catch {
          queueCalls = [];
        }
        // Kept for players installed before the queue became a list.
        const queueCall = queueCalls.length > 0 ? queueCalls[queueCalls.length - 1] : null;

        const suspended = Boolean(
          brandingOrg?.billingEnabled && brandingOrg.subscriptionStatus === "suspended",
        );
        const branding: PublicBranding | null | undefined = brandingChanged
          ? brandingOrg
            ? await publicBrandingForOrganization(brandingOrg as PublicBrandingOrganization)
            : null
          : undefined;

        const commands = await db
          .select({ id: schema.deviceCommands.id, kind: schema.deviceCommands.kind })
          .from(schema.deviceCommands)
          .where(
            and(
              eq(schema.deviceCommands.deviceId, device.id),
              eq(schema.deviceCommands.status, "queued"),
            ),
          )
          .limit(20);

        if (commands.length > 0) {
          const { inArray } = await import("drizzle-orm");
          await db
            .update(schema.deviceCommands)
            .set({ status: "done", deliveredAt: new Date(), completedAt: new Date() })
            .where(
              inArray(
                schema.deviceCommands.id,
                commands.map((c) => c.id),
              ),
            );
        }

        const contentRevision = playbackPlanRevision(playbackPlan);
        const mediaInventory = [
          ...(playbackPlan.playlist?.items ?? []),
          ...(playbackPlan.fallbackPlaylist?.items ?? []),
          ...playbackPlan.preloadItems,
        ]
          .filter(
            (item) =>
              (item.kind === "image" || item.kind === "video") &&
              Boolean(item.mediaAssetId && item.cacheKey),
          )
          .map((item) => ({
            mediaAssetId: item.mediaAssetId as string,
            cacheKey: item.cacheKey as string,
            kind: item.kind as "image" | "video",
            byteSize: item.byteSize ?? null,
            status: "ready" as const,
          }));

        return Response.json(
          {
            device: {
              id: device.id,
              name: device.name,
              canvasPreset: device.canvasPreset,
              enabledModes: Array.isArray(device.enabledModes)
                ? (device.enabledModes as string[])
                : ["display"],
              audioEnabled: device.audioEnabled,
              // Old rows predate the fade default. Preserve an explicit hard
              // cut, while every absent/legacy value adopts the platform fade.
              transitionEffect: device.transitionEffect === "none" ? "none" : "fade",
              screenWidth: device.screenWidth,
              screenHeight: device.screenHeight,
            },
            playlist: playbackPlan.playlist,
            // Independent from the visual cache and playback plan.
            audioChannel: device.ambientAudioConfig,
            preparationPending: playbackPlan.preparationPending,
            offlineSchedule: {
              fallbackPlaylist: playbackPlan.fallbackPlaylist,
              activeRule: playbackPlan.activeScheduleRule,
              preloadItems: playbackPlan.preloadItems,
              timezone: playbackPlan.timezone,
              serverTime: playbackPlan.serverTime,
            },
            ...(brandingChanged ? { branding } : {}),
            brandingVersion,
            queueCall,
            queueCalls,
            queueCallTheme,
            queueRevision,
            commands: commands.map((c) => c.kind),
            screenshotRequestIds: commands.filter((c) => c.kind === "screenshot").map((c) => c.id),
            syncIntervalMs: 60_000,
            manifestRevision: { revision, contentRevision, etag },
            mediaInventory,
            // Seed for the long-poll channel (/api/public/player/events).
            revision,
            // Database-derived companion to the in-memory realtime revision.
            // It remains valid when another Swarm replica serves the request.
            contentRevision,
            suspended,
          },
          { headers: { etag, "cache-control": "no-store" } },
        );
        } catch (cause) {
          console.error("[player/sync] falha inesperada:", cause);
          return Response.json({ error: "Falha ao sincronizar." }, { status: 500 });
        }
      },
    },
  },
});
