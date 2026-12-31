import { createFileRoute } from "@tanstack/react-router";

/**
 * The TV polls this while it waits to be linked. It authenticates with the
 * token it received at registration and learns whether a customer has claimed
 * its activation code — or whether the row is gone (screen deleted in the
 * Studio), which tells the app to wipe its cache and register again.
 */
export const Route = createFileRoute("/api/public/player/status")({
  server: {
    handlers: {
      POST: async ({ request }) => {
        const { recordTraffic } = await import("@/lib/admin/traffic.server");
        recordTraffic(0, 0);
        const { isDatabaseConfigured, getDb, schema } = await import("@/lib/db/index.server");
        if (!isDatabaseConfigured()) {
          return Response.json({ error: "Serviço indisponível." }, { status: 503 });
        }

        const { resolveDeviceByToken, hashDeviceToken } = await import("@/lib/player/player-auth.server");
        const device = await resolveDeviceByToken(request);
        // Unknown token: the screen was unlinked or removed.
        if (!device) {
          const authorization = request.headers.get("authorization") ?? "";
          const token = authorization.replace(/^Bearer\s+/i, "").trim();
          if (token) {
            const { eq } = await import("drizzle-orm");
            const revoked = await getDb()
              .select({ tokenHash: schema.deviceTokenRevocations.tokenHash })
              .from(schema.deviceTokenRevocations)
              .where(eq(schema.deviceTokenRevocations.tokenHash, hashDeviceToken(token)))
              .limit(1);
            if (revoked.length > 0) {
              return Response.json({ state: "revoked" }, { status: 410, headers: { "cache-control": "no-store" } });
            }
          }
          return Response.json({ error: "Não autorizado." }, { status: 401, headers: { "cache-control": "no-store" } });
        }

        // Optional push mode: the screen holds this request open and the server
        // answers the instant it is claimed, replaced, blocked or removed in the
        // Studio — pairing and "Substituir tela" become immediate instead of
        // waiting for the next poll.
        let wait = false;
        let applicationId = "";
        let clientBrandingVersion = "";
        try {
          const body = (await request.json()) as {
            wait?: unknown;
            applicationId?: unknown;
            brandingVersion?: unknown;
          };
          wait = body?.wait === true;
          if (typeof body?.applicationId === "string") applicationId = body.applicationId.trim().slice(0, 120);
          if (typeof body?.brandingVersion === "string") clientBrandingVersion = body.brandingVersion.trim().slice(0, 64);
        } catch {
          wait = false;
        }

        const { eq } = await import("drizzle-orm");
        await getDb()
          .update(schema.devices)
          .set({ lastSeenAt: new Date() })
          .where(eq(schema.devices.id, device.id));

        const isPending = !(device.organizationId && device.status === "active");
        if (wait && isPending && device.status !== "blocked") {
          const { waitForChange, revisionFor } = await import("@/lib/player/realtime.server");
          const since = revisionFor(device.id, null);
          const changed = await waitForChange(device.id, null, since);
          if (changed > since) {
            // Something happened to this row: re-read it and answer with the
            // fresh state (linked, blocked or a new code).
            const fresh = await resolveDeviceByToken(request);
            if (!fresh) return Response.json({ state: "revoked" }, { status: 410, headers: { "cache-control": "no-store" } });
            Object.assign(device, fresh);
          }
        }

        if (device.status === "blocked") {
          return Response.json({ state: "blocked" }, { headers: { "cache-control": "no-store" } });
        }

        if (device.organizationId && device.status === "active") {
          return Response.json(
            {
              state: "linked",
              device: {
                id: device.id,
                name: device.name,
                canvasPreset: device.canvasPreset,
                enabledModes: Array.isArray(device.enabledModes)
                  ? (device.enabledModes as string[])
                  : ["display"],
              },
            },
            { headers: { "cache-control": "no-store" } },
          );
        }

        const brand = await (
          await import("@/lib/settings/public-branding.server")
        ).publicBrandingForApplicationId(applicationId, clientBrandingVersion);
        return Response.json(
          {
            state: "waiting",
            activationCode: device.pairingCode,
            brandingVersion: brand.brandingVersion,
            ...(brand.branding !== undefined ? { branding: brand.branding } : {}),
          },
          { headers: { "cache-control": "no-store" } },
        );
      },
    },
  },
});
