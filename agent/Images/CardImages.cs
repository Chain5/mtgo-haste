using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Shiny.Card.Converters;
using Shiny.Card.ViewModels;
using WotC.MtGO.Client.Common.ServiceLocation;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Core;
using WotC.MtGO.Client.Model.Core.ResourceManagement;
using WotC.MtGO.Client.Model.ResourceManagement;

namespace Haste.Agent.Images;

/// <summary>
/// Has MTGO render each card once, the same way its own exporter does, into %LOCALAPPDATA%\Haste\cards\(catalog id).png,
/// where the client picks it up. Id 0 is the card back. Everything here runs on MTGO's UI thread, except file I/O.
/// </summary>
internal static class CardImages
{
    // Bump this when rendering changes for existing cards: all cached images are then deleted.
    private const string DrawingVersion = "2";
    private const int CardBackId = 0;
    private const int NoAvatarId = 0;
    private const string NoAvatarUri = "pack://application:,,,/SharedResources;component/Icons/Icon_Default_Avatar.png";
    private const double Scale = 2; // Relative to MTGO's rendering: a card with its border becomes 576 x 790.
    private static readonly TimeSpan ArtTimeout = TimeSpan.FromSeconds(20);
    private static readonly TimeSpan ArtPollInterval = TimeSpan.FromMilliseconds(50);
    private static readonly TimeSpan FramePollInterval = TimeSpan.FromMilliseconds(250); // The card may be redrawn on every poll.
    private static readonly string Folder = Path.Combine(AgentLog.Folder, "cards");
    private static readonly HashSet<int> Requested = [];
    private static readonly HashSet<int> RequestedAvatars = [];
    private static readonly Queue<(int PictureId, int CatalogId, string? RulesText)> Waiting = new();
    // MTGO's private cache of frame images. Nothing else reveals whether a frame image is still downloading.
    private static readonly FieldInfo? FramePicturesField =
        typeof(BitmapImageManager).GetField("m_bitmapcache", BindingFlags.Static | BindingFlags.NonPublic);
    private static bool _isDrawing;

    /// <summary>Requests the image of a card visible to the player. Returns immediately; repeated requests are free.</summary>
    public static void Request(int catalogId) => Request(catalogId, catalogId, rulesText: null);

    /// <summary>Requests the image of a card whose text differs from the printed one. The picture id identifies this specific text.</summary>
    public static void Request(int pictureId, int catalogId, string? rulesText)
    {
        if (Requested.Count == 0)
        {
            PrepareFolder();
            _ = DrawSymbolsAsync();
            AgentLog.Guard(CopyBackgrounds);
            Requested.Add(CardBackId);
            if (!File.Exists(PathOf(CardBackId)))
            {
                Waiting.Enqueue((CardBackId, CardBackId, null));
            }
        }
        if (catalogId > 0 && Requested.Add(pictureId) && !File.Exists(PathOf(pictureId)))
        {
            Waiting.Enqueue((pictureId, catalogId, rulesText));
            ResourcesOf(DefinitionOf(catalogId)).ForEach(resource => resource.Load(VisualResourcePriority.RequestedOffScreen));
        }
        if (!_isDrawing && Waiting.Count > 0)
        {
            _ = DrawWaitingAsync();
        }
    }

    /// <summary>Saves a player's avatar into the "avatars" folder. Id 0 is the default for players without one.</summary>
    public static void RequestAvatar(IAvatar? avatar)
    {
        int avatarId = avatar?.CardDefinition?.Id ?? NoAvatarId;
        if (!RequestedAvatars.Add(avatarId))
            return;

        Request(CardBackId); // Prepares the folder first; anything written before that may be deleted.
        string path = Path.Combine(Directory.CreateDirectory(Path.Combine(Folder, "avatars")).FullName, $"{avatarId}.png");
        if (!File.Exists(path))
        {
            _ = SaveAvatarAsync(avatarId == NoAvatarId ? null : avatar, path);
        }
        if (avatarId != NoAvatarId)
        {
            RequestAvatar(null); // The client shows the default until the real avatar is saved.
        }
    }

    // Writes to a temporary name first, because the client may read the file at any moment.
    public static void Save(BitmapSource bitmapSource, string path)
    {
        string unfinishedPath = path + ".tmp";
        using (FileStream fileStream = File.Create(unfinishedPath))
        {
            PngBitmapEncoder pngBitmapEncoder = new();
            pngBitmapEncoder.Frames.Add(BitmapFrame.Create(bitmapSource));
            pngBitmapEncoder.Save(fileStream);
        }
        File.Delete(path);
        File.Move(unfinishedPath, path);
    }

    private static async Task SaveAvatarAsync(IAvatar? avatar, string path)
    {
        try
        {
            ImageSource? imageSource = avatar is null ? new BitmapImage(new Uri(NoAvatarUri)) : avatar.AvatarImage ?? avatar.MiniAvatarImage;
            if (imageSource is not BitmapSource avatarImage)
                throw new FileNotFoundException("MTGO has no picture for it");

            // MTGO downloads avatars from its website; until the download finishes, the image is a single empty pixel.
            var downloadClock = Stopwatch.StartNew();
            while (avatarImage.IsDownloading && downloadClock.Elapsed < ArtTimeout)
            {
                await Task.Delay(ArtPollInterval);
            }
            if (avatarImage.IsDownloading || avatarImage.PixelWidth <= 1)
                throw new TimeoutException("MTGO did not download its picture");
            Save(avatarImage, path);
        }
        catch (Exception exception)
        {
            AgentLog.Write($"No avatar {Path.GetFileName(path)}: {exception}");
        }
    }

    // Copies MTGO's battlefield and combat backgrounds into the "backgrounds" folder, since Haste does not ship them.
    private static void CopyBackgrounds()
    {
        string folder = Directory.CreateDirectory(Path.Combine(Folder, "backgrounds")).FullName;
        foreach ((string name, string uri) in new[]
                 {
                     ("field.png", "pack://application:,,,/ThemeResources;component/gideonjura/images/playmat.png"),
                     ("field_active.png", "pack://application:,,,/ThemeResources;component/gideonjura/images/playmat_alt.png"),
                     ("combat.png", "pack://application:,,,/DuelScene;component/imagefiles/backgrounds/combat.png"),
                 })
        {
            string path = Path.Combine(folder, name);
            if (File.Exists(path))
                continue;
            using Stream source = Application.GetResourceStream(new Uri(uri)).Stream;
            using FileStream target = File.Create(path);
            source.CopyTo(target);
        }
    }

    private static async Task DrawSymbolsAsync()
    {
        try
        {
            await SymbolImages.DrawMissingAsync(Folder);
        }
        catch (Exception exception)
        {
            AgentLog.Write($"No mana symbols: {exception}");
        }
    }

    private static async Task DrawWaitingAsync()
    {
        _isDrawing = true;
        while (Waiting.Count > 0)
        {
            (int pictureId, int catalogId, string? rulesText) = Waiting.Dequeue();
            try
            {
                BitmapSource bitmapSource = catalogId == CardBackId ? DrawCardBack() : await DrawAsync(catalogId, rulesText);
                await Task.Run(() => Save(bitmapSource, PathOf(pictureId)));
            }
            catch (Exception exception)
            {
                // The client shows this card as text. It is not retried until MTGO restarts.
                AgentLog.Write($"No image for card {catalogId}: {exception}");
            }
        }
        _isDrawing = false;
    }

    private static async Task<BitmapSource> DrawAsync(int catalogId, string? rulesText)
    {
        ICardDefinition cardDefinition = DefinitionOf(catalogId);
        List<IVisualResource> resources = ResourcesOf(cardDefinition);
        var artClock = Stopwatch.StartNew();
        while (resources.Any(resource => resource.LoadState is VisualResourceLoadState.InQueue or VisualResourceLoadState.Processing))
        {
            if (artClock.Elapsed > ArtTimeout)
                throw new TimeoutException("MTGO did not finish downloading its art");
            await Task.Delay(ArtPollInterval);
        }
        // Until the art arrives, MTGO shows a placeholder. An image rendered with it would stay cached, and wrong, for months.
        if (cardDefinition.Resource is null || cardDefinition.Resource.View.OriginalString.Contains("DefaultArt"))
            throw new FileNotFoundException("MTGO has no art for it");

        // Decode the art here so it is already in MTGO's cache when the controls request it, and they render it immediately.
        var artFiles = resources.Select(resource => resource.View).Where(view => view.IsAbsoluteUri && view.IsFile).ToList();
        await Task.Run(() => artFiles.ForEach(view => ArtInFrameToBitmapConverter.Instance.GetOrCreateBitmapSource(view, isFoil: false)));

        // The game comes first: let pending MTGO and player work run before rendering the next card.
        await Dispatcher.Yield(DispatcherPriority.Background);
        BitmapSource cardImage = Draw(cardDefinition, rulesText);

        // For some cards MTGO downloads the frame only when it first renders them, and renders them without it in the
        // meantime, so render again once the download completes.
        var frameClock = Stopwatch.StartNew();
        while (IsDownloadingFrames() || HasNoFrame(cardImage))
        {
            if (frameClock.Elapsed > ArtTimeout)
                throw new TimeoutException("MTGO did not download its frame");
            await Task.Delay(FramePollInterval);
            if (!IsDownloadingFrames())
                cardImage = Draw(cardDefinition, rulesText);
        }
        return cardImage;
    }

    private static bool IsDownloadingFrames() =>
        FramePicturesField?.GetValue(null) is Dictionary<string, BitmapImage> framePictures
        && framePictures.Values.Any(framePicture => framePicture.CheckAccess() && framePicture.IsDownloading);

    // The area left of the text box always contains part of the frame.
    private static bool HasNoFrame(BitmapSource cardImage)
    {
        byte[] pixel = new byte[4];
        Int32Rect place = new((int)(cardImage.PixelWidth * 0.09), (int)(cardImage.PixelHeight * 0.75), 1, 1);
        cardImage.CopyPixels(place, pixel, stride: 4, offset: 0);
        return pixel[3] == 0;
    }

    private static BitmapSource Draw(ICardDefinition cardDefinition, string? rulesText)
    {
        using BaseCardViewModel baseCardViewModel = rulesText is null
            ? new BaseCardViewModel(cardDefinition)
            : new RetextedCardViewModel(cardDefinition, rulesText);
        bool wasInstantRender = ArtInFrameToBrushConverter.InstantRender;
        ArtInFrameToBrushConverter.InstantRender = true;
        try
        {
            // The two halves of a split card are side by side, so its image is wider than it is tall.
            string templateName = cardDefinition.IsSplitCard ? "baseCardViewZoom" : "baseCardViewExport";
            ContentPresenter contentPresenter = new()
            {
                ContentTemplate = (DataTemplate)Application.Current.FindResource(templateName),
                Content = new { CardViewModel = baseCardViewModel },
            };
            contentPresenter.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
            Size size = new(contentPresenter.DesiredSize.Width * Scale, contentPresenter.DesiredSize.Height * Scale);
            contentPresenter.Measure(size);
            contentPresenter.Arrange(new Rect(size));
            contentPresenter.UpdateLayout();
            return Render(contentPresenter, size);
        }
        finally
        {
            ArtInFrameToBrushConverter.InstantRender = wasInstantRender;
        }
    }

    private static BitmapSource Render(Visual visual, Size size)
    {
        RenderTargetBitmap renderTargetBitmap = new((int)size.Width, (int)size.Height, 96, 96, PixelFormats.Pbgra32);
        renderTargetBitmap.Render(visual);
        renderTargetBitmap.Freeze(); // Allows saving it from another thread.
        return renderTargetBitmap;
    }

    private static BitmapSource DrawCardBack()
    {
        BitmapImage cardBack = new(new Uri("pack://application:,,,/Card;component/ImageFiles/FrameAssets/texture_cardback.jpg"));
        Rect area = new(0, 0, 288 * Scale, 395 * Scale);
        DrawingVisual drawingVisual = new();
        using (DrawingContext drawingContext = drawingVisual.RenderOpen())
        {
            drawingContext.DrawRectangle(Brushes.Black, null, area);
            drawingContext.DrawImage(cardBack, Rect.Inflate(area, -10 * Scale, -10 * Scale));
        }
        return Render(drawingVisual, area.Size);
    }

    // A foil's catalog id is the regular printing's id plus one. Render the regular printing: foil is an animation and would
    // look like a smudge in a still image.
    private static ICardDefinition DefinitionOf(int catalogId)
    {
        ICardDataManager cardDataManager = ObjectProvider.Get<ICardDataManager>();
        // Not GetCardDefinitionForCatId: for an unknown id it returns the preceding card instead.
        if (!cardDataManager.TryGetCardDefinitionForCatId(catalogId, out ICardDefinition cardDefinition))
            throw new KeyNotFoundException($"MTGO does not know card {catalogId}");

        bool hasRegular = cardDataManager.TryGetCardDefinitionForCatId(catalogId - 1, out ICardDefinition regularDefinition)
            && regularDefinition.Name == cardDefinition.Name;
        return cardDefinition.IsPremium && hasRegular ? regularDefinition : cardDefinition;
    }

    private static List<IVisualResource> ResourcesOf(ICardDefinition cardDefinition) =>
        new[] { cardDefinition, cardDefinition.SplitCardLeftHalf, cardDefinition.SplitCardRightHalf }
            .Where(definition => definition is not null)
            .SelectMany(definition => new[]
            {
                definition.Resource,
                definition.AltResource,
                definition.AbilityOrEffectResource,
                definition.EmblemResource,
                definition.PlaneswalkerArtClipResource,
                definition.CardSpecificDecorationTextureResource,
                definition.AdditionalShaderArtTextureResource,
                definition.OverlayBleedResource,
            })
            .Where(resource => resource is not null)
            .Distinct()
            .ToList();

    private static string PathOf(int catalogId) => Path.Combine(Folder, $"{catalogId}.png");

    // A new MTGO version may bring corrected text or new frames, so the cache is cleared when the version changes.
    private static void PrepareFolder()
    {
        string version = $"{Process.GetCurrentProcess().MainModule.FileVersionInfo.FileVersion} {DrawingVersion}";
        string versionPath = Path.Combine(Folder, "version.txt");
        Directory.CreateDirectory(Folder);
        if (File.Exists(versionPath) && File.ReadAllText(versionPath) == version)
            return;

        foreach (string path in Directory.GetFiles(Folder, "*.png", SearchOption.AllDirectories))
        {
            File.Delete(path);
        }
        File.WriteAllText(versionPath, version);
    }

    // Applies an in-game rules text the same way MTGO does.
    private sealed class RetextedCardViewModel : BaseCardViewModel
    {
        public RetextedCardViewModel(ICardDefinition cardDefinition, string rulesText)
            : base(cardDefinition)
        {
            ProcessRules(rulesText);
            ProcessReminderAndFlavorText(RulesText, cardDefinition.FlavorText);
            UpdateStaticBackgroundKey(); // A token frame without text has no text box.
        }
    }
}
