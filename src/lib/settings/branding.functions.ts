import { createServerFn } from "@tanstack/react-start";
import { z } from "zod";
import { normalizeActivationBranding, type ActivationBrandStyle } from "@/lib/settings/activation-branding";

export type Branding = {
  organizationName: string;
  splashText: string | null;
  brandColor: string | null;
  website: string | null;
  phone: string | null;
  logoUrl: string | null;
  iconUrl: string | null;
  hasLogo: boolean;
  hasIcon: boolean;
  activationStyle: ActivationBrandStyle;
};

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

    const { createDownloadUrl } = await import("@/lib/storage.server");
    const [logoUrl, iconUrl] = await Promise.all([
      org.brandLogoKey ? createDownloadUrl(org.brandLogoKey, 3600).catch(() => null) : Promise.resolve(null),
      org.brandIconKey ? createDownloadUrl(org.brandIconKey, 3600).catch(() => null) : Promise.resolve(null),
    ]);

    return {
      organizationName: org.name,
      splashText: org.brandSplashText,
      brandColor: org.brandColor,
      website: org.brandWebsite,
      phone: org.brandPhone,
      logoUrl,
      iconUrl,
      hasLogo: Boolean(org.brandLogoKey),
      hasIcon: Boolean(org.brandIconKey),
      activationStyle: normalizeActivationBranding(org.brandActivationStyle),
    };
  },
);

export const updateBranding = createServerFn({ method: "POST" })
  .inputValidator((input: unknown) =>
    z
      .object({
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

    await getDb()
      .update(schema.organizations)
      .set({
        brandSplashText: data.splashText && data.splashText.length > 0 ? data.splashText : null,
        brandWebsite: data.website && data.website.length > 0 ? data.website : null,
        brandPhone: data.phone && data.phone.length > 0 ? data.phone : null,
        brandColor: data.brandColor,
        brandActivationStyle: normalizeActivationBranding(data.activationStyle),
      })
      .where(eq(schema.organizations.id, user.organizationId));

    const { notifyOrganization } = await import("@/lib/player/realtime.server");
    notifyOrganization(user.organizationId);

    return { ok: true };
  });

export const removeBrandIcon = createServerFn({ method: "POST" }).handler(async () => {
  const { getDb, schema } = await import("@/lib/db/index.server");
  const { requireUser } = await import("@/lib/auth/session.server");
  const { eq } = await import("drizzle-orm");
  const user = await requireUser();

  await getDb()
    .update(schema.organizations)
    .set({ brandIconKey: null })
    .where(eq(schema.organizations.id, user.organizationId));

  const { notifyOrganization } = await import("@/lib/player/realtime.server");
  notifyOrganization(user.organizationId);

  return { ok: true };
});

export const removeBrandLogo = createServerFn({ method: "POST" }).handler(async () => {
  const { getDb, schema } = await import("@/lib/db/index.server");
  const { requireUser } = await import("@/lib/auth/session.server");
  const { eq } = await import("drizzle-orm");
  const user = await requireUser();

  await getDb()
    .update(schema.organizations)
    .set({ brandLogoKey: null })
    .where(eq(schema.organizations.id, user.organizationId));

  const { notifyOrganization } = await import("@/lib/player/realtime.server");
  notifyOrganization(user.organizationId);

  return { ok: true };
});
