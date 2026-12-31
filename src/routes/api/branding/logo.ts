import { createFileRoute } from "@tanstack/react-router";

const MAX_LOGO_BYTES = 1_000_000;
const MAX_BACKGROUND_BYTES = 4_000_000;
const LOGO_TYPES = ["image/png", "image/jpeg", "image/webp", "image/svg+xml"];
const BACKGROUND_TYPES = ["image/png", "image/jpeg", "image/webp"];
const BRAND_COLUMNS = {
  logo: "brandLogoKey",
  icon: "brandIconKey",
  loadingBackground: "brandLoadingBackgroundKey",
  emptyBackground: "brandEmptyBackgroundKey",
} as const;

type BrandAssetKind = keyof typeof BRAND_COLUMNS;

/**
 * Uploads a brand image for the caller's organization. The kind is allowlisted,
 * and every object stays inside that organization's storage prefix.
 */
export const Route = createFileRoute("/api/branding/logo")({
  server: {
    handlers: {
      POST: async ({ request }) => {
        const { requireUser } = await import("@/lib/auth/session.server");
        let user;
        try {
          user = await requireUser();
        } catch {
          return Response.json({ error: "Sessão expirada. Entre novamente." }, { status: 401 });
        }

        const form = await request.formData();
        const rawKind = form.get("kind");
        const requestedKind = rawKind === null ? "logo" : String(rawKind);
        if (!Object.prototype.hasOwnProperty.call(BRAND_COLUMNS, requestedKind)) {
          return Response.json({ error: "Tipo de imagem inválido." }, { status: 400 });
        }
        const kind = requestedKind as BrandAssetKind;

        const file = form.get("file");
        if (!(file instanceof File)) {
          return Response.json({ error: "Envio inválido." }, { status: 400 });
        }
        const isBackground = kind === "loadingBackground" || kind === "emptyBackground";
        const allowedTypes = isBackground ? BACKGROUND_TYPES : LOGO_TYPES;
        if (!allowedTypes.includes(file.type)) {
          return Response.json(
            { error: isBackground ? "Use uma imagem PNG, JPG ou WEBP." : "Use PNG, JPG, WEBP ou SVG." },
            { status: 400 },
          );
        }
        const maxBytes = isBackground ? MAX_BACKGROUND_BYTES : MAX_LOGO_BYTES;
        if (file.size <= 0 || file.size > maxBytes) {
          return Response.json(
            { error: isBackground ? "A imagem de fundo deve ter até 4 MB." : "A logo deve ter até 1 MB." },
            { status: 400 },
          );
        }

        const extension =
          file.type === "image/png"
            ? "png"
            : file.type === "image/jpeg"
              ? "jpg"
              : file.type === "image/webp"
                ? "webp"
                : "svg";
        const key = `branding/${user.organizationId}/${kind}-${Date.now()}.${extension}`;

        try {
          const { putObject } = await import("@/lib/storage.server");
          await putObject(key, new Uint8Array(await file.arrayBuffer()), file.type);
        } catch (error) {
          console.error("[branding/logo] upload failed", error);
          return Response.json({ error: "Não foi possível enviar a imagem." }, { status: 502 });
        }

        const { getDb, schema } = await import("@/lib/db/index.server");
        const { eq } = await import("drizzle-orm");
        const column = BRAND_COLUMNS[kind];
        await getDb()
          .update(schema.organizations)
          .set({ [column]: key })
          .where(eq(schema.organizations.id, user.organizationId));

        const { notifyOrganization } = await import("@/lib/player/realtime.server");
        notifyOrganization(user.organizationId);

        return Response.json({ ok: true });
      },
    },
  },
});
