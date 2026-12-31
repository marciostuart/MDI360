import { useMutation, useQuery, useQueryClient } from "@tanstack/react-query";
import { useServerFn } from "@tanstack/react-start";
import { ImageUp, Loader2, Trash2 } from "lucide-react";
import { useEffect, useRef, useState } from "react";
import { toast } from "sonner";

import { Button } from "@/components/ui/button";
import { Card, CardContent, CardDescription, CardHeader, CardTitle } from "@/components/ui/card";
import { Input } from "@/components/ui/input";
import { Label } from "@/components/ui/label";
import { getBranding, removeBrandAsset, updateBranding } from "@/lib/settings/branding.functions";

type AssetKind = "logo" | "loadingBackground" | "emptyBackground";

const ASSETS: Array<{
  kind: AssetKind;
  label: string;
  accept: string;
  has: "hasLogo" | "hasLoadingBackground" | "hasEmptyBackground";
}> = [
  { kind: "logo", label: "Logomarca", accept: "image/png,image/jpeg,image/webp", has: "hasLogo" },
  {
    kind: "loadingBackground",
    label: "Fundo de carregamento e vínculo",
    accept: "image/png,image/jpeg,image/webp",
    has: "hasLoadingBackground",
  },
  {
    kind: "emptyBackground",
    label: "Fundo quando não há conteúdo",
    accept: "image/png,image/jpeg,image/webp",
    has: "hasEmptyBackground",
  },
];

export function BrandSettings() {
  const queryClient = useQueryClient();
  const brandingFn = useServerFn(getBranding);
  const updateFn = useServerFn(updateBranding);
  const removeAssetFn = useServerFn(removeBrandAsset);
  const fileRefs = useRef<Record<AssetKind, HTMLInputElement | null>>({
    logo: null,
    loadingBackground: null,
    emptyBackground: null,
  });

  const [applicationId, setApplicationId] = useState("");
  const [splashText, setSplashText] = useState("");
  const [website, setWebsite] = useState("");
  const [phone, setPhone] = useState("");
  const [brandColor, setBrandColor] = useState("#a3e635");
  const [loadingProgressColor, setLoadingProgressColor] = useState("#a3e635");
  const [uploadingKind, setUploadingKind] = useState<AssetKind | null>(null);

  const branding = useQuery({ queryKey: ["branding"], queryFn: () => brandingFn({}) });

  useEffect(() => {
    if (!branding.data) return;
    setApplicationId(branding.data.applicationId ?? "");
    setSplashText(branding.data.splashText ?? "");
    setWebsite(branding.data.website ?? "");
    setPhone(branding.data.phone ?? "");
    setBrandColor(branding.data.brandColor ?? "#a3e635");
    setLoadingProgressColor(branding.data.activationStyle.loading.progressColor ?? "#a3e635");
  }, [branding.data]);

  const refresh = () => queryClient.invalidateQueries({ queryKey: ["branding"] });

  const saveMutation = useMutation({
    mutationFn: () =>
      updateFn({
        data: {
          applicationId: applicationId.trim(),
          splashText: splashText.trim() || null,
          website: website.trim() || null,
          phone: phone.trim() || null,
          brandColor: brandColor || null,
          ...(branding.data
            ? {
                activationStyle: {
                  ...branding.data.activationStyle,
                  loading: { ...branding.data.activationStyle.loading, progressColor: loadingProgressColor },
                },
              }
            : {}),
        },
      }),
    onSuccess: async () => {
      toast.success("Personalização salva. Os aparelhos serão avisados automaticamente.");
      await refresh();
    },
    onError: () => toast.error("Não foi possível salvar a personalização."),
  });

  const removeMutation = useMutation({
    mutationFn: (kind: AssetKind) => removeAssetFn({ data: { kind } }),
    onSuccess: async () => {
      toast.success("Imagem removida.");
      await refresh();
    },
    onError: () => toast.error("Não foi possível remover a imagem."),
  });

  const uploadAsset = async (file: File, kind: AssetKind) => {
    setUploadingKind(kind);
    try {
      const form = new FormData();
      form.append("file", file);
      form.append("kind", kind);
      const response = await fetch("/api/branding/logo", { method: "POST", body: form });
      const payload = (await response.json()) as { error?: string };
      if (!response.ok) throw new Error(payload.error ?? "Falha no envio.");
      toast.success(kind === "logo" ? "Logomarca enviada." : "Imagem enviada.");
      await refresh();
    } catch (error) {
      toast.error(error instanceof Error ? error.message : "Falha no envio da imagem.");
    } finally {
      setUploadingKind(null);
      if (fileRefs.current[kind]) fileRefs.current[kind]!.value = "";
    }
  };

  const preview = (title: string, imageUrl: string | null | undefined, progressColor = brandColor) => (
    <div
      className="relative grid aspect-video place-items-center overflow-hidden rounded-lg bg-[#0b1220] px-4 text-center"
      style={{
        backgroundImage: imageUrl ? `url(${JSON.stringify(imageUrl)})` : undefined,
        backgroundPosition: "center",
        backgroundSize: "cover",
      }}
    >
      <div className="absolute inset-0 bg-[#0b1220]/35" />
      <div className="relative z-10 space-y-3">
        {branding.data?.logoUrl ? (
          <img src={branding.data.logoUrl} alt="" className="mx-auto max-h-12 max-w-[70%] object-contain" />
        ) : null}
        <p className="font-display text-sm font-semibold text-white">{title}</p>
        <div className="mx-auto h-1 w-12 rounded-full" style={{ backgroundColor: progressColor }} />
      </div>
    </div>
  );

  return (
    <div className="space-y-8">
      <header className="space-y-1">
        <h1 className="font-display text-2xl font-semibold tracking-tight">Personalização</h1>
        <p className="text-sm text-muted-foreground">
          Envie uma logomarca e escolha os fundos. Os aparelhos recebem mudanças automaticamente quando você salva.
        </p>
      </header>

      <div className="grid gap-6 lg:grid-cols-[1fr_360px]">
        <Card>
          <CardHeader>
            <CardTitle className="text-base">Identidade das telas</CardTitle>
            <CardDescription>Use imagens PNG, JPG ou WEBP.</CardDescription>
          </CardHeader>
          <CardContent className="space-y-6">
            {ASSETS.map((asset) => (
              <div key={asset.kind} className="space-y-2">
                <Label htmlFor={`brand-${asset.kind}`}>{asset.label}</Label>
                <input
                  ref={(element) => {
                    fileRefs.current[asset.kind] = element;
                  }}
                  id={`brand-${asset.kind}`}
                  type="file"
                  accept={asset.accept}
                  className="hidden"
                  onChange={(event) => {
                    const file = event.target.files?.[0];
                    if (file) void uploadAsset(file, asset.kind);
                  }}
                />
                <div className="flex flex-wrap items-center gap-3">
                  <Button
                    variant="outline"
                    onClick={() => fileRefs.current[asset.kind]?.click()}
                    disabled={uploadingKind !== null}
                  >
                    {uploadingKind === asset.kind ? (
                      <Loader2 className="size-4 animate-spin" />
                    ) : (
                      <ImageUp className="size-4" />
                    )}
                    Enviar imagem
                  </Button>
                  {branding.data?.[asset.has] ? (
                    <Button
                      variant="ghost"
                      className="text-muted-foreground"
                      onClick={() => removeMutation.mutate(asset.kind)}
                      disabled={removeMutation.isPending}
                    >
                      <Trash2 className="size-4" />
                      Remover
                    </Button>
                  ) : null}
                  <span className="text-xs text-muted-foreground">
                    {asset.kind === "logo" ? "Até 1 MB" : "Até 4 MB"}
                  </span>
                </div>
              </div>
            ))}

            <div className="space-y-2">
              <Label htmlFor="brand-application-id">ID do pacote Android</Label>
              <Input
                id="brand-application-id"
                value={applicationId}
                maxLength={120}
                placeholder="br.com.suaempresa.app"
                onChange={(event) => setApplicationId(event.target.value)}
              />
              <p className="text-xs text-muted-foreground">
                Necessário para personalizar a tela de vínculo antes de o aparelho ser associado à empresa.
              </p>
            </div>

            <div className="space-y-2">
              <Label htmlFor="splash-text">Nome exibido</Label>
              <Input
                id="splash-text"
                value={splashText}
                maxLength={80}
                placeholder={branding.data?.organizationName ?? "Nome da empresa"}
                onChange={(event) => setSplashText(event.target.value)}
              />
            </div>

            <div className="grid gap-4 sm:grid-cols-2">
              <div className="space-y-2">
                <Label htmlFor="brand-website">Site</Label>
                <Input
                  id="brand-website"
                  value={website}
                  maxLength={200}
                  placeholder="www.suaempresa.com.br"
                  onChange={(event) => setWebsite(event.target.value)}
                />
              </div>
              <div className="space-y-2">
                <Label htmlFor="brand-phone">Telefone</Label>
                <Input
                  id="brand-phone"
                  value={phone}
                  maxLength={100}
                  placeholder="(31) 98021-3332"
                  onChange={(event) => setPhone(event.target.value)}
                />
              </div>
            </div>

            <div className="space-y-2">
              <Label htmlFor="brand-color">Cor de destaque</Label>
              <div className="flex items-center gap-3">
                <input
                  id="brand-color"
                  type="color"
                  value={brandColor}
                  onChange={(event) => setBrandColor(event.target.value)}
                  className="h-10 w-14 cursor-pointer rounded-md border border-input bg-background"
                />
                <Input
                  value={brandColor}
                  onChange={(event) => setBrandColor(event.target.value)}
                  className="w-36 font-mono"
                  maxLength={7}
                />
              </div>
            </div>

            <div className="space-y-2">
              <Label htmlFor="brand-loading-progress-color">Cor da barra de carregamento</Label>
              <div className="flex items-center gap-3">
                <input
                  id="brand-loading-progress-color"
                  type="color"
                  value={loadingProgressColor}
                  onChange={(event) => setLoadingProgressColor(event.target.value)}
                  className="h-10 w-14 cursor-pointer rounded-md border border-input bg-background"
                />
                <Input
                  value={loadingProgressColor}
                  onChange={(event) => setLoadingProgressColor(event.target.value)}
                  className="w-36 font-mono"
                  maxLength={7}
                />
              </div>
              <p className="text-xs text-muted-foreground">Aplicada à barra de progresso do aplicativo quando os conteúdos são baixados.</p>
            </div>

            <Button onClick={() => saveMutation.mutate()} disabled={saveMutation.isPending}>
              {saveMutation.isPending ? <Loader2 className="size-4 animate-spin" /> : null}
              Salvar personalização
            </Button>
          </CardContent>
        </Card>

        <Card>
          <CardHeader>
            <CardTitle className="text-base">Prévia</CardTitle>
            <CardDescription>O mesmo padrão é aplicado às telas vinculadas.</CardDescription>
          </CardHeader>
          <CardContent className="space-y-3">
            <p className="text-xs font-medium text-muted-foreground">Conectando e carregando</p>
            {preview("Atualizando sistema...", branding.data?.loadingBackgroundUrl, loadingProgressColor)}
            <p className="text-xs font-medium text-muted-foreground">Sem conteúdo</p>
            {preview("Conteúdo indisponível", branding.data?.emptyBackgroundUrl)}
            <p className="text-xs text-muted-foreground">
              O ícone que aparece na home do Android é parte do APK e não muda pelo servidor.
            </p>
          </CardContent>
        </Card>
      </div>
    </div>
  );
}
