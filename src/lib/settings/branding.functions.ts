import { createServerFn } from "@tanstack/react-start";
import { z } from "zod";

import { normalizeActivationBranding, type ActivationBrandStyle } from "@/lib/settings/activation-branding";
import { publicBrandingForOrganization } from "@/lib/settings/public-branding.server";

export type Branding = {
  organizationName: string;
  applicationId: string | null;
  splashText: string | null;
  brandColor: string | null;
  website: string | null;
  phone: string | null;
  logoUrl: string | null;
  loadingBackgroundUrl: string | null;
  emptyBackgroundUrl: string | null;
  hasLogo: boolean;
  hasLoadingBackground: boolean;
  hasEmptyBackground: boolean;
  activationStyle: ActivationBrandStyle;
};

export type BrandingAssetKind = "logo" | "icon" | "loadingBackground" | "emptyBackground";

/** Branding of the caller's own organization. Never crosses tenants. */
export const getBranding = createServerFn({ method: "GET" }).handler(
  async (): Promise<Branding | null> => {
    const { isDatabaseConfigured, getDb, schema } = await import("@/lib/db/index.server");
    if (!isDatabaseConfigured()) return null;

    const { requireUser } = await import("@/lib/auth/session.server");
    const { eq } = await import("drizzle-orm");
    const user = await requireUser();

    const rows = await getDb()
      .select()
      .from(schema.organizations)
      .where(eq(schema.organizations.id, user.organizationId))
      .limit(1);

    const org = rows[0];
    if (!org) return null;
    const publicBranding = await publicBrandingForOrganization(org);

    return {
      organizationName: org.name,
      applicationId: org.brandApplicationId,
      splashText: org.brandSplashText,
      brandColor: org.brandColor,
      website: org.brandWebsite,
      phone: org.brandPhone,
      logoUrl: publicBranding.logoUrl,
      loadingBackgroundUrl: publicBranding.loadingBackgroundUrl,
      emptyBackgroundUrl: publicBranding.emptyBackgroundUrl,
      hasLogo: Boolean(org.brandLogoKey),
      hasLoadingBackground: Boolean(org.brandLoadingBackgroundKey),
      hasEmptyBackground: Boolean(org.brandEmptyBackgroundKey),
      activationStyle: publicBranding.activationStyle,
    };
  },
);

export const updateBranding = createServerFn({ method: "POST" })
  .inputValidator((input: unknown) =>
    z
      .object({
        applicationId: z
          .string()
          .trim()
          .max(120)
          .refine((value) => value === "" || /^[A-Za-z0-9._-]+$/.test(value), "Use o ID do pacote Android."),
        splashText: z.string().trim().max(80).nullable(),
        website: z.string().trim().max(200).nullable(),
        phone: z.string().trim().max(100).nullable(),
        brandColor: z
          .string()
          .trim()
          .regex(/^#[0-9a-fA-F]{6}$/, "Use uma cor no formato #RRGGBB")
          .nullable(),
        activationStyle: z.unknown().optional(),
      })
      .parse(input),
  )
  .handler(async ({ data }) => {
    const { getDb, schema } = await import("@/lib/db/index.server");
    const { requireUser } = await import("@/lib/auth/session.server");
    const { eq } = await import("drizzle-orm");
    const user = await requireUser();

    const update: Partial<typeof schema.organizations.$inferInsert> = {
      brandApplicationId: data.applicationId.trim() || null,
      brandSplashText: data.splashText && data.splashText.length > 0 ? data.splashText : null,
      brandWebsite: data.website && data.website.length > 0 ? data.website : null,
      brandPhone: data.phone && data.phone.length > 0 ? data.phone : null,
      brandColor: data.brandColor,
    };
    if (data.activationStyle !== undefined) {
      update.brandActivationStyle = normalizeActivationBranding(data.activationStyle);
    }

    await getDb()
      .update(schema.organizations)
      .set(update)
      .where(eq(schema.organizations.id, user.organizationId));

    const { notifyOrganization } = await import("@/lib/player/realtime.server");
    notifyOrganization(user.organizationId);

    return { ok: true };
  });

async function removeAssetForOrganization(kind: BrandingAssetKind, organizationId: string) {
  const { getDb, schema } = await import("@/lib/db/index.server");
  const { eq } = await import("drizzle-orm");
  const update = {
    logo: { brandLogoKey: null },
    icon: { brandIconKey: null },
    loadingBackground: { brandLoadingBackgroundKey: null },
    emptyBackground: { brandEmptyBackgroundKey: null },
  }[kind];

  await getDb()
    .update(schema.organizations)
    .set(update)
    .where(eq(schema.organizations.id, organizationId));

  const { notifyOrganization } = await import("@/lib/player/realtime.server");
  notifyOrganization(organizationId);
}

export const removeBrandAsset = createServerFn({ method: "POST" })
  .inputValidator((input: unknown) =>
    z.object({ kind: z.enum(["logo", "icon", "loadingBackground", "emptyBackground"]) }).parse(input),
  )
  .handler(async ({ data }) => {
    const { requireUser } = await import("@/lib/auth/session.server");
    const user = await requireUser();
    await removeAssetForOrganization(data.kind, user.organizationId);
    return { ok: true };
  });

export const removeBrandLogo = createServerFn({ method: "POST" }).handler(async () => {
  const { requireUser } = await import("@/lib/auth/session.server");
  const user = await requireUser();
  await removeAssetForOrganization("logo", user.organizationId);
  return { ok: true };
});

export const removeBrandIcon = createServerFn({ method: "POST" }).handler(async () => {
  const { requireUser } = await import("@/lib/auth/session.server");
  const user = await requireUser();
  await removeAssetForOrganization("icon", user.organizationId);
  return { ok: true };
});
